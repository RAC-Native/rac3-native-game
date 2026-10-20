// Headless: decompile functions and their callees to a depth; writes <outdir>/<entry>.c and
// <outdir>/callgraph.tsv (caller, callsite, callee). args: <outdir> <depth> <addr>...
//@category rac3-native
import ghidra.app.script.GhidraScript;
import ghidra.app.decompiler.*;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.io.*;
import java.util.*;
public class R3Tree extends GhidraScript {
    @Override protected void run() throws Exception {
        String[] a = getScriptArgs();
        File out = new File(a[0]); out.mkdirs();
        int depth = Integer.parseInt(a[1]);
        DecompInterface di = new DecompInterface();
        di.openProgram(currentProgram);
        Set<Address> done = new HashSet<>();
        Deque<Object[]> q = new ArrayDeque<>();
        for (int i = 2; i < a.length; i++) q.add(new Object[]{toAddr(a[i]), 0});
        try (PrintWriter cg = new PrintWriter(new FileWriter(new File(out, "callgraph.tsv"), true))) {
            while (!q.isEmpty()) {
                Object[] it = q.poll();
                Function f = getFunctionContaining((Address) it[0]);
                if (f == null) f = createFunction((Address) it[0], null);
                if (f == null || !done.add(f.getEntryPoint())) continue;
                int d = (Integer) it[1];
                DecompileResults r = di.decompileFunction(f, 120, monitor);
                String c = (r != null && r.getDecompiledFunction() != null) ? r.getDecompiledFunction().getC() : "(decompile failed)\n";
                try (FileWriter w = new FileWriter(new File(out, f.getEntryPoint().toString() + ".c"))) {
                    w.write("// entry " + f.getEntryPoint() + " size " + f.getBody().getNumAddresses() + " name " + f.getName() + " depth " + d + "\n" + c);
                }
                for (Address src : f.getBody().getAddresses(true)) {
                    for (Reference ref : getReferencesFrom(src)) {
                        if (!ref.getReferenceType().isCall()) continue;
                        Function cal = getFunctionAt(ref.getToAddress());
                        cg.println(f.getEntryPoint() + "\t" + src + "\t" + ref.getToAddress() + "\t" + (cal == null ? "?" : cal.getName()));
                        if (d < depth) q.add(new Object[]{ref.getToAddress(), d + 1});
                    }
                }
            }
        }
        println("decompiled " + done.size());
    }
}
