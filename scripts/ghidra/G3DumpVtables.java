// Dumps vtables (32-bit / x86): simbolos "vftable", entradas de 4 bytes (getInt).
// Args: [rutaSalida, [maxEntradas por vtable (default 32)]]
// @category VisualRea

import java.io.FileWriter;
import java.io.PrintWriter;

import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.Symbol;
import ghidra.program.model.symbol.SymbolIterator;

public class G3DumpVtables extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        String outPath = args[0];
        int max = 32;
        if (args.length > 1) {
            max = Integer.parseInt(args[1]);
        }

        try (PrintWriter w = new PrintWriter(new FileWriter(outPath))) {
            SymbolIterator it = currentProgram.getSymbolTable().getSymbols("vftable");
            while (it.hasNext()) {
                Symbol sym = it.next();
                String nm = sym.getName();
                Address start = sym.getAddress();
                w.println("==== vftable: " + nm + " @ " + start + " ====");
                for (int i = 0; i < max; i++) {
                    Address entryAddr;
                    try {
                        entryAddr = start.add(i * 4); // x86: punteros de 4 bytes
                    } catch (Exception ex) {
                        w.println("  [" + i + "] <addr invalid>");
                        break;
                    }
                    if (!currentProgram.getMemory().contains(entryAddr)) {
                        w.println("  [" + i + "] <EOF/no memory>");
                        break;
                    }
                    long ptr;
                    try {
                        ptr = currentProgram.getMemory().getInt(entryAddr);
                    } catch (Exception ex) {
                        w.println("  [" + i + "] <read failed>");
                        break;
                    }
                    if (ptr == 0 || ptr > 0x7fffffffL) {
                        w.println("  [" + i + "] " + String.format("0x%08x", ptr) + "  -> <nulo/fuera>");
                        continue;
                    }
                    Address fAddr = currentProgram.getAddressFactory().getDefaultAddressSpace().getAddress(ptr);
                    if (!currentProgram.getMemory().contains(fAddr)) {
                        w.println("  [" + i + "] " + String.format("0x%08x", ptr) + "  -> <fuera de memoria>");
                        continue;
                    }
                    Function fn = currentProgram.getFunctionManager().getFunctionContaining(fAddr);
                    String fname = (fn != null) ? fn.getName() : "(anon)";
                    w.println("  [" + i + "] " + String.format("0x%08x", ptr) + "  -> " + fname);
                }
                w.println();
            }
            w.println("// VTABLES_OK");
        }
        println("VTABLES_OK -> " + outPath);
    }
}
