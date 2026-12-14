// Encuentra simbolos "::vftable" y lista su direccion + primeras entradas (4 bytes).
// Args: [rutaSalida]
// @category VisualRea

import java.io.FileWriter;
import java.io.PrintWriter;

import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.Symbol;
import ghidra.program.model.symbol.SymbolIterator;

public class G3DumpClassVtables extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        String outPath = args[0];
        int max = 20;

        try (PrintWriter w = new PrintWriter(new FileWriter(outPath))) {
            // Buscar cualquier simbolo con "::vftable" o "wrapper"
            for (String filter : new String[] { "::vftable", "wrapper" }) {
                SymbolIterator it = currentProgram.getSymbolTable().getSymbols(filter);
                w.println("##### filtro: " + filter);
                while (it.hasNext()) {
                    Symbol sym = it.next();
                    String nm = sym.getName();
                    Address addr = sym.getAddress();
                    w.println("SYM: " + nm + " @ " + addr);
                    // Si parece vtable, volcar entradas
                    if (nm.endsWith("vftable") || nm.contains("vftable")) {
                        for (int i = 0; i < max; i++) {
                            Address ea = addr.add(i * 4);
                            if (!currentProgram.getMemory().contains(ea)) {
                                w.println("  [" + i + "] <EOF>");
                                break;
                            }
                            long p = currentProgram.getMemory().getInt(ea);
                            if (p == 0 || p > 0x7fffffffL) {
                                w.println("  [" + i + "] " + String.format("0x%08x", p) + " <nulo/fuera>");
                                continue;
                            }
                            Address fa = currentProgram.getAddressFactory().getDefaultAddressSpace().getAddress(p);
                            if (!currentProgram.getMemory().contains(fa)) {
                                w.println("  [" + i + "] " + String.format("0x%08x", p) + " <fuera>");
                                continue;
                            }
                            Function fn = currentProgram.getFunctionManager().getFunctionContaining(fa);
                            String fname = (fn != null) ? fn.getName() : "(anon)";
                            w.println("  [" + i + "] " + String.format("0x%08x", p) + " -> " + fname);
                        }
                        w.println();
                    }
                }
                w.println();
            }
            w.println("// CLASS_VTABLES_OK");
        }
        println("CLASS_VTABLES_OK -> " + outPath);
    }
}
