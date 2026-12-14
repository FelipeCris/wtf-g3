// Busca funciones cuyo nombre contiene un patrón y descompila hasta maxCount.
// Args: [patron, maxCount, rutaSalida]
// @category VisualRea

import java.io.FileWriter;
import java.io.PrintWriter;

import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.decompiler.DecompiledFunction;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.Function;

public class G3DumpPatternFuncs extends GhidraScript {
    private static final int TIMEOUT_SECONDS = 90;

    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        String pattern = args[0];
        int maxCount = args.length > 1 ? Integer.parseInt(args[1]) : 40;
        String outPath = args[args.length - 1];

        DecompInterface decompiler = new DecompInterface();
        if (!decompiler.openProgram(currentProgram)) {
            throw new IllegalStateException(decompiler.getLastMessage());
        }

        try (PrintWriter w = new PrintWriter(new FileWriter(outPath))) {
            int count = 0;
            String pl = pattern.toLowerCase();
            for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
                if (count >= maxCount) break;
                monitor.checkCancelled();
                String name = f.getName();
                if (!name.toLowerCase().contains(pl)) continue;
                DecompileResults r = decompiler.decompileFunction(f, TIMEOUT_SECONDS, monitor);
                DecompiledFunction df = r.getDecompiledFunction();
                w.println("==== " + name + " @ " + f.getEntryPoint() + " ====");
                if (r.decompileCompleted() && df != null && !df.getC().isBlank()) {
                    w.println(df.getC());
                } else {
                    w.println("// ERROR: " + r.getErrorMessage());
                }
                w.println();
                count++;
            }
            w.println("// DONE: " + count + " functions matching '" + pattern + "'");
        } finally {
            decompiler.dispose();
        }
        println("DUMP_OK -> " + outPath + " (" + maxCount + " max)");
    }
}
