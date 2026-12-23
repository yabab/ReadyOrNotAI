// Decompile selected functions of the (unanalyzed) game exe on demand.
// Headless usage: -postScript Decompile.java <requests.tsv> <outDir>
//   requests.tsv lines:  <RVA hex> \t <name>
// Each function is written to <outDir>/<name>_<rva>.c. Function bounds come from the
// PE exception directory (.pdata) so no auto-analysis is needed.
// @category NeoAI
import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.SourceType;
import java.io.BufferedReader;
import java.io.File;
import java.io.FileReader;
import java.io.PrintWriter;

public class Decompile extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] a = getScriptArgs();
        new File(a[1]).mkdirs();
        DecompInterface dec = new DecompInterface();
        dec.openProgram(currentProgram);
        String line;
        try (BufferedReader r = new BufferedReader(new FileReader(a[0]))) {
            while ((line = r.readLine()) != null) {
                line = line.trim();
                if (line.isEmpty() || line.startsWith("#")) continue;
                String[] p = line.split("\t");
                Address addr = currentProgram.getImageBase().add(Long.parseLong(p[0], 16));
                String name = p.length > 1 ? p[1].replaceAll("[^A-Za-z0-9_]", "_") : "fn";
                disassemble(addr);
                Function f = getFunctionAt(addr);
                if (f == null) f = createFunction(addr, name);
                if (f == null) {
                    println("no function at " + addr);
                    continue;
                }
                try {
                    f.setName(name, SourceType.USER_DEFINED);
                } catch (Exception e) {
                    // duplicate name: keep the existing one
                }
                DecompileResults res = dec.decompileFunction(f, 120, monitor);
                try (PrintWriter w = new PrintWriter(a[1] + "/" + name + "_" + p[0] + ".c")) {
                    w.println("// RVA 0x" + p[0] + "  " + name);
                    if (res.decompileCompleted()) w.print(res.getDecompiledFunction().getC());
                    else w.println("// decompile failed: " + res.getErrorMessage());
                }
            }
        }
        dec.dispose();
    }
}
