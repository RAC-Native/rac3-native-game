// Headless: function inventory CSV (address,size,name,callers,callees). args: <out.csv>
//@category rac3-native
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.*;
import java.io.*;
public class R3Inventory extends GhidraScript {
    @Override protected void run() throws Exception {
        try (PrintWriter w = new PrintWriter(new FileWriter(getScriptArgs()[0]))) {
            w.println("address,size,name,callers,callees");
            int n = 0;
            for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
                long sz = f.getBody().getMaxAddress().subtract(f.getEntryPoint()) + 1;
                w.println("0x" + f.getEntryPoint() + "," + sz + "," + f.getName() + "," +
                    f.getCallingFunctions(monitor).size() + "," + f.getCalledFunctions(monitor).size());
                n++;
            }
            println("functions: " + n);
        }
    }
}
