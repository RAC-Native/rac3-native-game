// Headless: rename/create functions. args: <addr>=<name> ...  (run without -readOnly to save)
//@category rac3-native
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.SourceType;
public class R3Rename extends GhidraScript {
    @Override protected void run() throws Exception {
        for (String s : getScriptArgs()) {
            String[] kv = s.split("=", 2);
            Function f = getFunctionAt(toAddr(kv[0]));
            if (f == null) f = createFunction(toAddr(kv[0]), null);
            if (f == null) { println("no function at " + kv[0]); continue; }
            f.setName(kv[1], SourceType.USER_DEFINED);
            println(kv[0] + " -> " + kv[1]);
        }
    }
}
