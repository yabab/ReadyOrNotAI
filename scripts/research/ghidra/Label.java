// Label functions/vtables/globals in the imported game exe from the TSVs written by idmap.py.
// Headless usage: -postScript Label.java <dir containing execs.tsv vtables.tsv globals.tsv>
// @category NeoAI
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.symbol.SourceType;
import java.io.BufferedReader;
import java.io.FileReader;

public class Label extends GhidraScript {
    private Address at(String hex) throws Exception {
        return currentProgram.getImageBase().add(Long.parseLong(hex, 16));
    }

    private static String clean(String s) {
        return s.replaceAll("[^A-Za-z0-9_:]", "_");
    }

    @Override
    public void run() throws Exception {
        String dir = getScriptArgs()[0];
        String line;
        int n = 0;
        try (BufferedReader r = new BufferedReader(new FileReader(dir + "/execs.tsv"))) {
            while ((line = r.readLine()) != null) {
                String[] p = line.split("\t");
                String name = clean(p[1]).replace("::", "::exec");
                createLabel(at(p[0]), name.replace("::", "__"), true, SourceType.USER_DEFINED);
                n++;
            }
        }
        try (BufferedReader r = new BufferedReader(new FileReader(dir + "/vtables.tsv"))) {
            while ((line = r.readLine()) != null) {
                String[] p = line.split("\t");
                createLabel(at(p[0]), clean(p[2]), true, SourceType.USER_DEFINED);
                n++;
            }
        }
        try (BufferedReader r = new BufferedReader(new FileReader(dir + "/globals.tsv"))) {
            while ((line = r.readLine()) != null) {
                String[] p = line.split("\t");
                createLabel(at(p[0]), clean(p[1]).replace("::", "__"), true, SourceType.USER_DEFINED);
                n++;
            }
        }
        println("labels: " + n);
    }
}
