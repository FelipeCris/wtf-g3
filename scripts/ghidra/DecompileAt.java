// Decompile functions selected by raw entry address. For stripped binaries where
// a target (e.g. a pthread start routine reached only via a code pointer) was not
// turned into a function by auto-analysis: this disassembles and creates a function
// at the address first, then decompiles it.
// Args: one or more hex addresses (e.g. 002ce6ec or 0x2ce6ec).
// @category VisualRea

import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.decompiler.DecompiledFunction;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;

public class DecompileAt extends GhidraScript {
    private static final int TIMEOUT_SECONDS = 120;

    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        if (args.length == 0) {
            throw new IllegalArgumentException("Specify at least one hex address");
        }
        DecompInterface decompiler = new DecompInterface();
        try {
            if (!decompiler.openProgram(currentProgram)) {
                throw new IllegalStateException(decompiler.getLastMessage());
            }
            for (String a : args) {
                monitor.checkCancelled();
                String hex = a.toLowerCase().startsWith("0x") ? a.substring(2) : a;
                Address addr = currentProgram.getAddressFactory().getDefaultAddressSpace()
                        .getAddress(Long.parseLong(hex, 16));
                Function fn = getFunctionContaining(addr);
                if (fn == null) {
                    disassemble(addr);
                    fn = createFunction(addr, null);
                }
                if (fn == null) {
                    println("<<could not create function at " + addr + ">>");
                    continue;
                }
                DecompileResults result = decompiler.decompileFunction(fn, TIMEOUT_SECONDS, monitor);
                DecompiledFunction dc = result.getDecompiledFunction();
                if (!result.decompileCompleted() || dc == null || dc.getC().isBlank()) {
                    println("<<decompile failed at " + addr + ": " + result.getErrorMessage() + ">>");
                    continue;
                }
                println("==== FUNC @ " + fn.getEntryPoint() + " (requested " + addr + ") ====");
                println(dc.getC());
                println("==== END FUNC @ " + fn.getEntryPoint() + " ====");
            }
        } finally {
            decompiler.dispose();
        }
        println("DECOMPILE_OK");
    }
}
