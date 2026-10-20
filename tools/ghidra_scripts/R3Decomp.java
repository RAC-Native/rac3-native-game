// Headless: decompile the function containing each address; write <outdir>/<entry>.c
// args: <outdir> <addr>...
//@category rac3-native
import ghidra.app.script.GhidraScript;
import ghidra.app.decompiler.*;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import java.io.*;
public class R3Decomp extends GhidraScript {
    @Override protected void run() throws Exception {
        String[] a = getScriptArgs();
        File out = new File(a[0]); out.mkdirs();
        DecompInterface di = new DecompInterface();
        di.openProgram(currentProgram);
        for (int i = 1; i < a.length; i++) {
            Address addr = toAddr(a[i]);
            Function f = getFunctionContaining(addr);
            if (f == null) {
                f = createFunction(addr, null);
                if (f == null) { println("no function at " + a[i]); continue; }
            }
            DecompileResults r = di.decompileFunction(f, 120, monitor);
            String c = (r != null && r.getDecompiledFunction() != null) ? r.getDecompiledFunction().getC() : "(decompile failed)\n";
            try (FileWriter w = new FileWriter(new File(out, f.getEntryPoint().toString() + ".c"))) {
                w.write("// entry " + f.getEntryPoint() + " size " + f.getBody().getNumAddresses() + " name " + f.getName() + "\n" + c);
            }
            println("wrote " + f.getEntryPoint());
        }
    }
}
