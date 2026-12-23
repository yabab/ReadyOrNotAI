// Replacement for Ghidra's ghidra.framework.store.FileIDFactory, loaded from Ghidra/patch.
// The stock class binds a ServerSocket to the wildcard address just to read a port number for
// uniqueness, which raises a Windows Firewall prompt. A random UUID needs no socket.
// decomp.ps1 compiles this into the patch folder before running headless.
package ghidra.framework.store;

public class FileIDFactory {
    private FileIDFactory() {
    }

    public static String createFileID() {
        return java.util.UUID.randomUUID().toString().replace("-", "")
                + Long.toHexString(System.nanoTime());
    }
}
