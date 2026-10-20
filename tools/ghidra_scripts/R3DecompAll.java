// Headless: decompile every function to <outdir>/<entry>.c. args: <outdir>
//@category rac3-native
import ghidra.app.script.GhidraScript;
import ghidra.app.decompiler.*;
import ghidra.program.model.listing.Function;
import java.io.*;
public class R3DecompAll extends GhidraScript {
    @Override protected void run() throws Exception {
        File out = new File(getScriptArgs()[0]); out.mkdirs();
        DecompInterface di = new DecompInterface();
        di.openProgram(currentProgram);
        int n = 0;
        for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
            DecompileResults r = di.decompileFunction(f, 120, monitor);
            String c = (r != null && r.getDecompiledFunction() != null) ? r.getDecompiledFunction().getC() : "(decompile failed)\n";
            try (FileWriter w = new FileWriter(new File(out, f.getEntryPoint().toString() + ".c"))) {
                w.write("// entry " + f.getEntryPoint() + " size " + f.getBody().getNumAddresses() + " name " + f.getName() + "\n" + c);
            }
            n++;
        }
        println("decompiled " + n);
    }
}
