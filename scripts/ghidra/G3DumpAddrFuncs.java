// Decompila la función que contiene cada dirección dada (hex).
// Args: [addr1, addr2, ..., rutaSalida]
// @category VisualRea

import java.io.FileWriter;
import java.io.PrintWriter;
import java.util.Arrays;
import java.util.LinkedHashSet;
import java.util.Set;

import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.decompiler.DecompiledFunction;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;

public class G3DumpAddrFuncs extends GhidraScript {
    private static final int TIMEOUT_SECONDS = 90;

    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        if (args.length < 2) {
            throw new IllegalArgumentException("Necesita >=1 direccion y 1 ruta de salida");
        }
        String outPath = args[args.length - 1];
        Set<String> requested = new LinkedHashSet<>(Arrays.asList(args));
        requested.remove(outPath);

        DecompInterface decompiler = new DecompInterface();
        if (!decompiler.openProgram(currentProgram)) {
            throw new IllegalStateException(decompiler.getLastMessage());
        }

        try (PrintWriter w = new PrintWriter(new FileWriter(outPath))) {
            for (String addrStr : requested) {
                Address ea = currentProgram.getAddressFactory().getAddress(addrStr);
                Function f = currentProgram.getFunctionManager().getFunctionContaining(ea);
                if (f == null) {
                    w.println("==== " + addrStr + " :: NO FUNCION ====");
                    continue;
                }
                DecompileResults r = decompiler.decompileFunction(f, TIMEOUT_SECONDS, monitor);
                DecompiledFunction df = r.getDecompiledFunction();
                w.println("==== " + f.getName() + " @ " + ea + " (entry " + f.getEntryPoint() + ") ====");
                if (r.decompileCompleted() && df != null && !df.getC().isBlank()) {
                    w.println(df.getC());
                } else {
                    w.println("// ERROR: " + r.getErrorMessage());
                }
                w.println();
            }
            w.println("// DUMP_OK");
        } finally {
            decompiler.dispose();
        }
        println("DUMP_OK -> " + outPath);
    }
}
