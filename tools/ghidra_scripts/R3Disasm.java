// Headless: disassemble [start,end) to a file. args: <out.txt> <start> <end>
//@category rac3-native
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.*;
import ghidra.program.model.address.*;
import java.io.*;
public class R3Disasm extends GhidraScript {
    @Override protected void run() throws Exception {
        String[] a = getScriptArgs();
        Address s = toAddr(a[1]), e = toAddr(a[2]);
        try (PrintWriter w = new PrintWriter(new FileWriter(a[0]))) {
            InstructionIterator it = currentProgram.getListing().getInstructions(new AddressSet(s, e.subtract(1)), true);
            while (it.hasNext()) {
                Instruction i = it.next();
                Function f = getFunctionAt(i.getAddress());
                if (f != null) w.println("\n; ---- " + f.getName());
                w.println(i.getAddress() + "  " + i.toString());
            }
        }
    }
}
