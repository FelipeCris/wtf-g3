// Lista todas las funciones globales de un binario a un archivo.
// Args: [rutaSalida]
// @category VisualRea

import java.io.FileWriter;
import java.io.PrintWriter;
import java.util.LinkedHashSet;
import java.util.Set;

import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.Function;

public class G3ListFuncs extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        String outPath = args[args.length - 1];
        try (PrintWriter w = new PrintWriter(new FileWriter(outPath))) {
            Set<String> names = new LinkedHashSet<>();
            int count = 0;
            for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
                count++;
                names.add(f.getName() + "\t@" + f.getEntryPoint().toString());
            }
            w.println("# total funciones: " + count);
            for (String n : names) {
                w.println(n);
            }
            w.println("// LIST_OK");
        }
        println("LIST_OK -> " + outPath + " (" + count + " funcs)");
    }
}
