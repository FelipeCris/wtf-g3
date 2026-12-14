// Encuentra funciones que referencian una dirección y las descompila.
// Args: [direccionHex (ej 10021580), rutaSalida]
// @category VisualRea

import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.ReferenceIterator;
import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.decompiler.DecompiledFunction;
import ghidra.app.script.GhidraScript;

import java.io.FileWriter;
import java.io.PrintWriter;
import java.util.LinkedHashSet;
import java.util.Set;

public class G3DumpXrefFuncs extends GhidraScript {
    private static final int TIMEOUT_SECONDS = 90;

    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        Address target = currentProgram.getAddressFactory().getAddress(args[0]);
        String outPath = args[args.length - 1];

        Set<String> funcAddrs = new LinkedHashSet<>();
        ReferenceIterator it = currentProgram.getReferenceManager().getReferencesTo(target);
        while (it.hasNext()) {
            Function f = currentProgram.getFunctionManager().getFunctionContaining(it.next().getFromAddress());
            if (f != null) funcAddrs.add(f.getEntryPoint().toString());
        }

        DecompInterface decompiler = new DecompInterface();
        decompiler.openProgram(currentProgram);

        try (PrintWriter w = new PrintWriter(new FileWriter(outPath))) {
            w.println("// Target: " + target + " | " + funcAddrs.size() + " funciones referencian");
            for (String fa : funcAddrs) {
                Address ea = currentProgram.getAddressFactory().getAddress(fa);
                Function f = currentProgram.getFunctionManager().getFunctionAt(ea);
                if (f == null) continue;
                DecompileResults r = decompiler.decompileFunction(f, TIMEOUT_SECONDS, monitor);
                DecompiledFunction df = r.getDecompiledFunction();
                w.println("\n==== " + f.getName() + " @ " + ea + " ====");
                if (r.decompileCompleted() && df != null && !df.getC().isBlank()) w.println(df.getC());
                else w.println("// ERROR: " + r.getErrorMessage());
            }
            w.println("\n// DUMP_OK");
        } finally {
            decompiler.dispose();
        }
        println("DUMP_OK -> " + outPath);
    }
}
