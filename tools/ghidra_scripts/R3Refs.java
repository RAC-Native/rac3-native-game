// Headless: references to each address. args: <addr>...
//@category rac3-native
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.Reference;
public class R3Refs extends GhidraScript {
    @Override protected void run() throws Exception {
        for (String s : getScriptArgs()) {
            println("== refs to " + s);
            for (Reference r : getReferencesTo(toAddr(s))) {
                Function c = getFunctionContaining(r.getFromAddress());
                println("  " + r.getReferenceType() + " " + r.getFromAddress() + " in " + (c == null ? "?" : c.getName() + "@" + c.getEntryPoint()));
            }
        }
    }
}
