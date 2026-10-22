#include <runtime/kernel/ee_hw.h>

#include <runtime/kernel/ee_memory.h>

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

// a scratchpad channel's transfer, normal mode (ch 9: RAM -> SPR, ch 8: SPR -> RAM), whole at once
void dma_spr(int ch) {
    const uint32_t base = ch == 8 ? 0x1000d000u : 0x1000d400u;
    const uint32_t chcr = reg(base), madr = reg(base + 0x10), qwc = reg(base + 0x20) & 0xffffu;
    uint32_t sadr = reg(base + 0x80) & 0x3ff0u;
    if (((chcr >> 2) & 3) != 0) {
        std::fprintf(stderr, "[ee_hw] SPR DMA ch%d mode %u not modelled\n", ch, (chcr >> 2) & 3);
        return;
    }
    uint8_t* spr = ee_get_scratchpad_base();
    for (uint32_t q = 0; q < qwc; ++q) {
        const uint32_t ram = ((madr + q * 16) & ~15u) & 0x01ffffffu;
        uint8_t* s = spr + ((sadr + q * 16) & 0x3ff0u);
        if (ch == 9) std::memcpy(s, ee_get_ram_base() + ram, 16);
        else std::memcpy(ee_ram_ptr_write(ram, 16), s, 16);
    }
    sadr = (sadr + qwc * 16) & 0x3ff0u;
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
        return;
    }
    // the other DMA channels' CHCR (VIF0 0x10008000, VIF1 0x10009000, GIF 0x1000a000, IPU 0x1000b000 / b400, SIF
    // 0x1000c000 / c400 / c800): complete at once, as the interpreter has them (what they carry is not read yet:
    // the GS replica and the VIFs take it once their parts of the game are ported)
    if ((value & 0x100u) != 0 && (addr == 0x10008000u || addr == 0x10009000u || addr == 0x1000a000u || addr == 0x1000b000u ||
                                  addr == 0x1000b400u || addr == 0x1000c000u || addr == 0x1000c400u || addr == 0x1000c800u))
        g_regs[addr] = value & ~0x100u;
}

void hw_reset() {
    g_regs.clear();
    g_gs_priv.clear();
}

std::unordered_map<uint32_t, uint32_t> hw_state_save() { return g_regs; }

void hw_state_restore(const std::unordered_map<uint32_t, uint32_t>& s) { g_regs = s; }

}  // namespace rac3
