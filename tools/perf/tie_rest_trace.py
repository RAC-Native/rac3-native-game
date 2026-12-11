# T2 survey: wrap every memory access of the tie rest ports (src/perf/world_tie_rest_hand.cpp) in trc(site, addr), a per-site address range
# log written at exit to $TIE_TRC. Usage: tie_rest_trace.py <ports.cpp> <traced.cpp> <sites.tsv>; build the traced file in place of the
# ports in a scratch binary, run it, restore.
import re, sys
src, dst, sites = sys.argv[1], sys.argv[2], sys.argv[3]
s = open(src).read()
pat = re.compile(r'\b(lbu_|lhu_|lw_|ld_|lqc2_|sb_|sh_|sw_|sd_)\(')
out = []; i = 0; n = 0; tab = []
lines_at = [0]
for m in pat.finditer(s):
    if m.start() < i: continue
    j = m.end(); depth = 0; k = j
    while True:
        c = s[k]
        if c == '(': depth += 1
        elif c == ')':
            if depth == 0: break
            depth -= 1
        elif c == ',' and depth == 0: break
        k += 1
    arg = s[j:k]
    line = s.count('\n', 0, m.start()) + 1
    fn = s.rfind('TrRet tie_', 0, m.start()); fname = s[fn+6:s.index('(', fn)] if fn >= 0 else '?'
    out.append(s[i:j]); out.append(f'trc({n}, {arg})'); i = k
    tab.append(f'{n}\t{fname}\t{line}\t{m.group(1)}\t{arg.strip()}'); n += 1
out.append(s[i:])
r = ''.join(out)
hdr = '''#include <algorithm>
#include <cstdio>
#include <vector>
#include <cstdlib>
namespace { struct TrcSite { uint32_t lo = 0xffffffffu, hi = 0; uint64_t n = 0, inst = 0, cls = 0; uint32_t offs = 0; uint64_t coffs[4] = {}; }; TrcSite g_trc[%d];
struct TrcDump { ~TrcDump() { FILE* f = std::fopen(std::getenv("TIE_TRC") ? std::getenv("TIE_TRC") : "tie_trc.txt", "w"); if (!f) return;
  for (int i = 0; i < %d; ++i) if (g_trc[i].n) std::fprintf(f, "%%d %%08x %%08x %%llu %%llu %%08x %%llu %%016llx%%016llx%%016llx%%016llx\\n", i, g_trc[i].lo, g_trc[i].hi, (unsigned long long)g_trc[i].n, (unsigned long long)g_trc[i].inst, g_trc[i].offs, (unsigned long long)g_trc[i].cls, (unsigned long long)g_trc[i].coffs[3], (unsigned long long)g_trc[i].coffs[2], (unsigned long long)g_trc[i].coffs[1], (unsigned long long)g_trc[i].coffs[0]); std::fclose(f); } } g_trc_dump;
inline uint32_t trc(int s, uint32_t a) { TrcSite& t = g_trc[s]; if (a < t.lo) t.lo = a; if (a > t.hi) t.hi = a; ++t.n;
  const uint32_t tb = ::rac3::eer::lw_(LV(0x001e0f54u)); if (a >= tb && a < tb + 0x20u * 4096u) { ++t.inst; t.offs |= 1u << ((a - tb) & 31u); return a; }
  static std::vector<uint32_t> cl; static uint64_t calls = 0;
  if ((calls++ & 0xffff) == 0) { cl.clear(); const uint32_t n = ::rac3::eer::lw_(LV(0x001e0f50u)), t = LV(0x0023c580u); for (uint32_t i = 0; i < n && i < 4096; ++i) cl.push_back(::rac3::eer::lw_(t + 4 * i)); std::sort(cl.begin(), cl.end()); }
  auto it = std::upper_bound(cl.begin(), cl.end(), a); if (it != cl.begin() && a - *(it - 1) < 0x100u) { const uint32_t o = a - *(it - 1); ++t.cls; t.coffs[o >> 6] |= 1ull << (o & 63); }
  return a; } }
''' % (n, n)
# after the last #include
p = r.rfind('#include'); p = r.index('\n', p) + 1
r = r[:p] + hdr + r[p:]
open(dst, 'w').write(r); open(sites, 'w').write('\n'.join(tab) + '\n')
print(n, 'sites')
