// Decompile every function that references a defined string containing any of
// the given substrings. Intended for stripped binaries where functions have no
// names: selection is driven by string cross-references instead.
// Args: one or more substrings (case-insensitive) to match against string data.
// @category VisualRea

import java.util.ArrayList;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Set;

import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.decompiler.DecompiledFunction;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Data;
import ghidra.program.model.listing.DataIterator;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.Reference;
import ghidra.program.model.symbol.ReferenceManager;

public class DecompileByString extends GhidraScript {
    private static final int TIMEOUT_SECONDS = 90;

    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        if (args.length == 0) {
            throw new IllegalArgumentException("Specify at least one string substring");
        }
        List<String> needles = new ArrayList<>();
        for (String a : args) {
            needles.add(a.toLowerCase());
        }

        ReferenceManager refMgr = currentProgram.getReferenceManager();
        DecompInterface decompiler = new DecompInterface();
        Set<Address> doneFuncs = new LinkedHashSet<>();
        try {
            if (!decompiler.openProgram(currentProgram)) {
                throw new IllegalStateException(decompiler.getLastMessage());
            }
            DataIterator it = currentProgram.getListing().getDefinedData(true);
            while (it.hasNext()) {
                monitor.checkCancelled();
                Data d = it.next();
                if (d == null || !d.hasStringValue()) {
                    continue;
                }
                Object val = d.getValue();
                if (val == null) {
                    continue;
                }
                String s = val.toString();
                String sl = s.toLowerCase();
                boolean hit = false;
                for (String n : needles) {
                    if (sl.contains(n)) { hit = true; break; }
                }
                if (!hit) {
                    continue;
                }
                Address strAddr = d.getMinAddress();
                println("STRING @ " + strAddr + " : " + s);
                for (Reference ref : refMgr.getReferencesTo(strAddr)) {
                    Address from = ref.getFromAddress();
                    Function fn = getFunctionContaining(from);
                    if (fn == null) {
                        println("  xref from " + from + " (no containing function)");
                        continue;
                    }
                    Address entry = fn.getEntryPoint();
                    println("  xref from " + from + " in FUNC @ " + entry);
                    if (!doneFuncs.add(entry)) {
                        continue;
                    }
                    DecompileResults result = decompiler.decompileFunction(fn, TIMEOUT_SECONDS, monitor);
                    DecompiledFunction dc = result.getDecompiledFunction();
                    if (!result.decompileCompleted() || dc == null || dc.getC().isBlank()) {
                        println("  <<decompile failed: " + result.getErrorMessage() + ">>");
                        continue;
                    }
                    println("==== FUNC @ " + entry + " ====");
                    println(dc.getC());
                    println("==== END FUNC @ " + entry + " ====");
                }
            }
        } finally {
            decompiler.dispose();
        }
        println("DECOMPILE_OK");
    }
}
