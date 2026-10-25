#include <runtime/kernel/ee_hw.h>

#include <runtime/kernel/ee_kernel.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/vu/vu0.h>

#include <algorithm>
#include <cstring>
#include <vector>

#include <cstdio>
#include <cstring>
#include <unordered_map>

namespace rac3 {

namespace {
std::unordered_map<uint32_t, uint32_t> g_regs;
std::unordered_map<uint32_t, uint64_t> g_gs_priv;

uint32_t reg(uint32_t a) {
    const auto it = g_regs.find(a);
    return it == g_regs.end() ? 0u : it->second;
}

DmaSink g_sink = nullptr;

// a source-chain or normal transfer on channel `ch` (0 VIF0, 1 VIF1, 2 GIF), the DMAC's walk of the tags
void dma_chain(int ch, uint32_t base) {
    uint32_t chcr = reg(base);
    const uint32_t mode = (chcr >> 2) & 3;
    const bool tte = (chcr & 0x40u) != 0, tie = (chcr & 0x80u) != 0;
    std::vector<uint8_t> stream;  // the transfer's data, in order, for the sink
    auto copy = [&](uint32_t addr, uint32_t bytes) {
        if (g_sink == nullptr || ch == 0) return;
        const size_t at = stream.size();
        stream.resize(at + bytes);
        for (uint32_t k = 0; k < bytes; k += 4) {
            const uint32_t w = ee_read<uint32_t>((addr + k) & 0x01fffffcu);
            std::memcpy(stream.data() + at + k, &w, 4);
        }
    };
    auto data = [&](uint32_t addr, uint32_t qwc) {
        if (qwc != 0) copy(addr & 0x7ffffff0u, qwc * 16);
    };
    struct Flush {  // (the stream handed on as the transfer stops, whatever path it stops by)
        std::vector<uint8_t>& s;
        int ch;
        ~Flush() {
            if (g_sink != nullptr && !s.empty()) g_sink(ch, s.data(), s.size());
        }
    } flush{stream, ch};
    if (mode == 0) {  // normal: QWC quadwords from MADR
        if (ch == 0) {  // VIF0: its codes (the micro programs' MPG)
            std::vector<uint32_t> words((reg(base + 0x20) & 0xffffu) * 4);
            for (size_t k = 0; k < words.size(); ++k) words[k] = ee_read<uint32_t>(((reg(base + 0x10) & 0x7ffffff0u) + 4 * static_cast<uint32_t>(k)) & 0x01fffffcu);
            vu0::vif0_send(words);
        }
        data(reg(base + 0x10), reg(base + 0x20) & 0xffffu);
        g_regs[base + 0x10] = reg(base + 0x10) + 16 * (reg(base + 0x20) & 0xffffu);
        g_regs[base + 0x20] = 0;
        g_regs[base] = chcr & ~0x100u;
        return;
    }
    if (mode != 1) {
        std::fprintf(stderr, "[ee_hw] DMA ch%d mode %u not modelled\n", ch, mode);
        g_regs[base] = chcr & ~0x100u;
        return;
    }
    uint32_t tadr = reg(base + 0x30);
    uint32_t asr0 = reg(base + 0x40), asr1 = reg(base + 0x50);
    int asp = static_cast<int>((chcr >> 4) & 3);
    if (ch == 0) {  // VIF0: VU0's micro programs (the VIF codes MPG), the whole chain
        vu0::vif0_send_chain(tadr, tte);
    }
    for (int guard = 0; guard < 0x100000; ++guard) {
        const uint64_t tag = ee_read<uint64_t>(tadr & 0x01fffff0u);
        const uint32_t qwc = static_cast<uint32_t>(tag & 0xffff), id = static_cast<uint32_t>(tag >> 28) & 7;
        const bool irq = (tag >> 31) & 1;
        const uint32_t addr = static_cast<uint32_t>(tag >> 32) & 0x7ffffff0u;
        if (tte && ch == 1) {  // the tag's quadword: its lower half as VIF NOPs, its upper half the VIF codes (the data stays aligned)
            stream.resize(stream.size() + 8, 0);
            copy(tadr + 8, 8);
        }
        chcr = (chcr & 0xffffu) | (static_cast<uint32_t>(tag) & 0xffff0000u);  // the TAG field: the tag's upper half
        bool end = false;
        uint32_t next = tadr + 16;
        switch (id) {
        case 0: data(addr, qwc); end = true; break;                                     // refe
        case 1: data(tadr + 16, qwc); next = tadr + 16 + qwc * 16; break;              // cnt
        case 2: data(tadr + 16, qwc); next = addr; break;                               // next
        case 3: case 4: data(addr, qwc); break;                                         // ref / refs
        case 5:                                                                          // call
            data(tadr + 16, qwc);
            if (asp == 0) asr0 = tadr + 16 + qwc * 16;
            else asr1 = tadr + 16 + qwc * 16;
            asp = std::min(asp + 1, 2);
            next = addr;
            break;
        case 6:                                                                          // ret
            data(tadr + 16, qwc);
            if (asp > 0) {
                --asp;
                next = asp == 1 ? asr1 : asr0;
            } else {
                end = true;
            }
            break;
        default: data(tadr + 16, qwc); end = true; break;                               // end
        }
        g_regs[base + 0x10] = (id == 0 || id == 3 || id == 4 ? addr : tadr + 16) + qwc * 16;  // MADR past the data
        g_regs[base + 0x20] = 0;
        tadr = next;
        if (end || (irq && tie)) break;
    }
    g_regs[base + 0x30] = tadr;
    g_regs[base + 0x40] = asr0;
    g_regs[base + 0x50] = asr1;
    chcr = (chcr & ~0x30u) | (static_cast<uint32_t>(asp) << 4);
    g_regs[base] = chcr & ~0x100u;
}

// a scratchpad channel's transfer, whole at once (ch 9: RAM -> SPR, normal or source chain; ch 8: SPR -> RAM, normal)
void dma_spr(int ch) {
    const uint32_t base = ch == 8 ? 0x1000d000u : 0x1000d400u;
    const uint32_t chcr = reg(base), mode = (chcr >> 2) & 3;
    uint32_t sadr = reg(base + 0x80) & 0x3ff0u;
    uint8_t* spr = ee_get_scratchpad_base();
    // qwc quadwords between RAM at `madr` and the scratchpad at sadr (which wraps at 16 KB)
    auto move = [&](uint32_t madr, uint32_t qwc) {
        for (uint32_t q = 0; q < qwc; ++q) {
            const uint32_t ram = ((madr + q * 16) & ~15u) & 0x01ffffffu;
            uint8_t* sp = spr + ((sadr + q * 16) & 0x3ff0u);
            if (ch == 9) std::memcpy(sp, ee_get_ram_base() + ram, 16);
            else std::memcpy(ee_ram_ptr_write(ram, 16), sp, 16);
        }
        sadr = (sadr + qwc * 16) & 0x3ff0u;
    };
    if (mode == 0) {
        move(reg(base + 0x10), reg(base + 0x20) & 0xffffu);
    } else if (mode == 1 && ch == 9) {  // source chain: the tags in RAM from TADR
        const bool tte = (chcr & 0x40u) != 0;
        uint32_t tadr = reg(base + 0x30);
        for (int guard = 0; guard < 0x100000; ++guard) {
            const uint64_t tag = ee_read<uint64_t>(tadr & 0x01fffff0u);
            const uint32_t qwc = static_cast<uint32_t>(tag & 0xffff), id = static_cast<uint32_t>(tag >> 28) & 7;
            const uint32_t addr = static_cast<uint32_t>(tag >> 32) & 0x7ffffff0u;
            if (tte) move(tadr, 1);  // (the tag's quadword itself)
            bool end = false;
            uint32_t next = tadr + 16;
            switch (id) {
            case 0: move(addr, qwc); end = true; break;                                // refe
            case 1: move(tadr + 16, qwc); next = tadr + 16 + qwc * 16; break;         // cnt
            case 2: move(tadr + 16, qwc); next = addr; break;                          // next
            case 3: case 4: move(addr, qwc); break;                                    // ref / refs
            default: move(tadr + 16, qwc); end = true; break;                          // end (call / ret: not met)
            }
            g_regs[base + 0x10] = (id == 0 || id == 3 || id == 4 ? addr : tadr + 16) + qwc * 16;
            tadr = next;
            if (end || (((tag >> 31) & 1) != 0 && (chcr & 0x80u) != 0)) break;
        }
        g_regs[base + 0x30] = tadr;
    } else {
        std::fprintf(stderr, "[ee_hw] SPR DMA ch%d mode %u not modelled\n", ch, mode);
        return;
    }
    g_regs[base + 0x80] = sadr;
    g_regs[base + 0x20] = 0;
}
}  // namespace

uint32_t hw_read32(uint32_t addr) {
    addr &= 0x1ffffffcu;
    if ((addr >> 16) == 0x1200u) return 0;  // (the GS's privileged registers read 0, as in the interpreter)
    return reg(addr);
}

uint64_t hw_read64(uint32_t addr) {
    addr &= 0x1ffffff8u;
    if ((addr >> 16) == 0x1200u) return 0;
    return static_cast<uint64_t>(reg(addr)) | (static_cast<uint64_t>(reg(addr + 4)) << 32);
}

void hw_write64(uint32_t addr, uint64_t value) {
    addr &= 0x1ffffff8u;
    if ((addr >> 16) == 0x1200u) {
        g_gs_priv[addr & 0xffffu] = value;
        return;
    }
    hw_write32(addr, static_cast<uint32_t>(value));
    hw_write32(addr + 4, static_cast<uint32_t>(value >> 32));
}

void hw_set_dma_sink(DmaSink sink) { g_sink = sink; }

bool hw_write128(uint32_t addr, uint64_t lo, uint64_t hi) {
    const uint32_t a = addr & 0x1ffffff0u;
    if (a != 0x10004000u && a != 0x10005000u && a != 0x10006000u) return false;
    uint8_t q[16];
    std::memcpy(q, &lo, 8);
    std::memcpy(q + 8, &hi, 8);
    if (a == 0x10004000u) {  // VIF0's FIFO: its codes (MPG)
        std::vector<uint32_t> words(4);
        std::memcpy(words.data(), q, 16);
        vu0::vif0_send(words);
    } else if (g_sink != nullptr) {
        g_sink(a == 0x10005000u ? 1 : 2, q, 16);
    }
    return true;
}

uint64_t hw_gs_priv(uint32_t offset) {
    const auto it = g_gs_priv.find(offset);
    return it == g_gs_priv.end() ? 0 : it->second;
}

void hw_write32(uint32_t addr, uint32_t value) {
    addr &= 0x1ffffffcu;
    if ((addr >> 16) == 0x1200u) {
        g_gs_priv[addr & 0xffffu] = value;
        return;
    }
    g_regs[addr] = value;
    if ((addr == 0x1000d000u || addr == 0x1000d400u) && (value & 0x100u) != 0) {
        dma_spr(addr == 0x1000d000u ? 8 : 9);
        g_regs[addr] = value & ~0x100u;  // STR cleared: the transfer is complete
        kernel_raise_dmac(addr == 0x1000d000u ? 8 : 9);
        return;
    }
    // the other DMA channels' CHCR (VIF0 0x10008000, VIF1 0x10009000, GIF 0x1000a000, IPU 0x1000b000 / b400, SIF
    // 0x1000c000 / c400 / c800): complete at once, as the interpreter has them (what they carry is not read yet:
    // the GS replica and the VIFs take it once their parts of the game are ported)
    if ((value & 0x100u) != 0 && (addr == 0x10008000u || addr == 0x10009000u || addr == 0x1000a000u)) {
        dma_chain(addr == 0x10008000u ? 0 : addr == 0x10009000u ? 1 : 2, addr);
        kernel_raise_dmac(addr == 0x10008000u ? 0 : addr == 0x10009000u ? 1 : 2);
        return;
    }
    if ((value & 0x100u) != 0 && (addr == 0x1000b000u || addr == 0x1000b400u || addr == 0x1000c000u || addr == 0x1000c400u ||
                                  addr == 0x1000c800u)) {
        g_regs[addr] = value & ~0x100u;
        static const uint32_t base[] = {0x10008000u, 0x10009000u, 0x1000a000u, 0x1000b000u, 0x1000b400u, 0x1000c000u, 0x1000c400u, 0x1000c800u};
        for (int ch = 0; ch < 8; ++ch)
            if (base[ch] == addr) kernel_raise_dmac(ch);  // its end's interrupt, delivered when time passes
    }
}

void hw_reset() {
    g_regs.clear();
    g_gs_priv.clear();
}

uint32_t hw_vsync_field_flip() {
    g_gs_priv[0x1000] ^= 0x2000u;
    return static_cast<uint32_t>(g_gs_priv[0x1000] >> 13) & 1;
}

HwState hw_state_save() { return HwState{g_regs, g_gs_priv}; }

void hw_state_restore(const HwState& s) {
    g_regs = s.regs;
    g_gs_priv = s.gs_priv;
}

}  // namespace rac3
