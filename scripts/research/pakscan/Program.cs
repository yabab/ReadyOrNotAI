// Find which cooked packages mention given names (a property or function a blueprint touches
// is always in the package's name table). Reads the game's paks, writes nothing.
// Usage: PakScan <paksDir> <oodleDll> <name> [name ...]
using System.Text;
using CUE4Parse.Compression;
using CUE4Parse.Encryption.Aes;
using CUE4Parse.FileProvider;
using CUE4Parse.UE4.Objects.Core.Misc;
using CUE4Parse.UE4.Versions;

var paks = args[0];
OodleHelper.Initialize(args[1]);
var needles = args.Skip(2).Select(n => (Name: n, Bytes: Encoding.ASCII.GetBytes(n + "\0"))).ToArray();

var provider = new DefaultFileProvider(paks, SearchOption.TopDirectoryOnly, new VersionContainer(EGame.GAME_UE5_3), StringComparer.OrdinalIgnoreCase);
provider.Initialize();
provider.SubmitKey(new FGuid(), new FAesKey(new byte[32]));

int scanned = 0, failed = 0;
foreach (var file in provider.Files.Values)
{
    var path = file.Path;
    if (!path.EndsWith(".uasset", StringComparison.OrdinalIgnoreCase) && !path.EndsWith(".umap", StringComparison.OrdinalIgnoreCase)) continue;
    byte[] data;
    try { data = file.Read(); }
    catch (Exception e) { if (failed++ < 3) Console.Error.WriteLine($"{path}: {e.Message}"); continue; }
    scanned++;
    var span = new ReadOnlySpan<byte>(data);
    foreach (var needle in needles)
        if (span.IndexOf(needle.Bytes) >= 0) Console.WriteLine($"{needle.Name}\t{path}");
}
Console.Error.WriteLine($"mounted files={provider.Files.Count} scanned={scanned} failed={failed}");
