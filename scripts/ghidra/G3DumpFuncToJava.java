// Decompila funciones y escribe el C en un archivo (evita ambiguedad de stdout).
// Args: [funcion1, funcion2, ..., rutaSalida]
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
import ghidra.program.model.listing.Function;

public class G3DumpFuncToJava extends GhidraScript {
    private static final int TIMEOUT_SECONDS = 90;

    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        if (args.length < 2) {
            throw new IllegalArgumentException("Necesita >=1 funcion y 1 ruta de salida");
        }
        String outPath = args[args.length - 1];
        Set<String> requested = new LinkedHashSet<>(Arrays.asList(args));
        requested.remove(outPath);

        DecompInterface decompiler = new DecompInterface();
        if (!decompiler.openProgram(currentProgram)) {
            throw new IllegalStateException(decompiler.getLastMessage());
        }

        try (PrintWriter w = new PrintWriter(new FileWriter(outPath))) {
            Set<String> found = new LinkedHashSet<>();
            for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
                monitor.checkCancelled();
                String name = f.getName();
                if (!requested.contains(name)) {
                    continue;
                }
                found.add(name);
                DecompileResults r = decompiler.decompileFunction(f, TIMEOUT_SECONDS, monitor);
                DecompiledFunction df = r.getDecompiledFunction();
                w.println("==== " + name + " @ " + f.getEntryPoint() + " ====");
                if (r.decompileCompleted() && df != null && !df.getC().isBlank()) {
                    w.println(df.getC());
                } else {
                    w.println("// ERROR: " + r.getErrorMessage());
                }
                w.println();
            }
            Set<String> missing = new LinkedHashSet<>(requested);
            missing.removeAll(found);
            if (!missing.isEmpty()) {
                w.println("// NO ENCONTRADAS: " + missing);
            }
            w.println("// DUMP_OK");
        } finally {
            decompiler.dispose();
        }
        println("DUMP_OK -> " + outPath);
    }
}
