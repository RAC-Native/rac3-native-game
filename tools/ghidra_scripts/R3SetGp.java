// Headless: set the gp register's value over every executable block (gp-relative refs resolve).
// args: <gp hex>
//@category rac3-native
import ghidra.app.script.GhidraScript;
import ghidra.program.model.lang.Register;
import ghidra.program.model.mem.MemoryBlock;
import java.math.BigInteger;
public class R3SetGp extends GhidraScript {
    @Override protected void run() throws Exception {
        BigInteger gp = new BigInteger(getScriptArgs()[0].replace("0x", ""), 16);
        Register r = currentProgram.getRegister("gp");
        for (MemoryBlock b : currentProgram.getMemory().getBlocks()) {
            if (!b.isInitialized()) continue;
            currentProgram.getProgramContext().setValue(r, b.getStart(), b.getEnd(), gp);
            println("gp set on " + b.getName());
        }
    }
}
