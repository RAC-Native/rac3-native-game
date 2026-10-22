// Headless: the callers of a function, recursively (a call tree upwards). args: <depth> <addr>...
//@category rac3-native
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.Function;
import java.util.*;
public class R3Callers extends GhidraScript {
    int max;
    void up(Function f, int d, Set<Function> path) throws Exception {
        String pad = "  ".repeat(d);
        println(pad + f.getEntryPoint() + " " + f.getName());
        if (d >= max || !path.add(f)) return;
        for (Function c : f.getCallingFunctions(monitor)) up(c, d + 1, path);
        path.remove(f);
    }
    @Override protected void run() throws Exception {
        String[] a = getScriptArgs();
        max = Integer.parseInt(a[0]);
        for (int i = 1; i < a.length; i++) {
            Function f = getFunctionContaining(toAddr(a[i]));
            if (f == null) { println("no function at " + a[i]); continue; }
            up(f, 0, new HashSet<>());
        }
    }
}
