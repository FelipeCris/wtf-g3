// Decompile functions selected by exact name.
// @category VisualRea

import java.util.Arrays;
import java.util.LinkedHashSet;
import java.util.Set;

import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.decompiler.DecompiledFunction;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.Function;

public class DecompileFunctions extends GhidraScript {
    private static final int TIMEOUT_SECONDS = 60;

    @Override
    public void run() throws Exception {
        Set<String> missing = new LinkedHashSet<>(Arrays.asList(getScriptArgs()));
        if (missing.isEmpty()) {
            throw new IllegalArgumentException("Specify at least one function name");
        }
        Set<String> requested = Set.copyOf(missing);

        DecompInterface decompiler = new DecompInterface();
        try {
            if (!decompiler.openProgram(currentProgram)) {
                throw new IllegalStateException(decompiler.getLastMessage());
            }
            for (Function function : currentProgram.getFunctionManager().getFunctions(true)) {
                monitor.checkCancelled();
                String name = function.getName();
                if (!requested.contains(name)) {
                    continue;
                }
                missing.remove(name);
                DecompileResults result = decompiler.decompileFunction(function, TIMEOUT_SECONDS, monitor);
                DecompiledFunction decompiled = result.getDecompiledFunction();
                if (!result.decompileCompleted() || decompiled == null || decompiled.getC().isBlank()) {
                    throw new IllegalStateException(
                        "Decompilation failed for " + name + ": " + result.getErrorMessage());
                }
                println("Function " + name + " @ " + function.getEntryPoint());
                println(decompiled.getC());
            }
        } finally {
            decompiler.dispose();
        }
        if (!missing.isEmpty()) {
            throw new IllegalArgumentException("Functions not found: " + String.join(", ", missing));
        }
        println("DECOMPILE_OK");
    }
}
