// Dump cooked assets (loose files extracted with repak) to JSON using a Dumper-7 usmap.
// Usage: AssetDump <extractedRoot> <usmap> <outDir> [substring filter ...]
using System.Text;
using CUE4Parse.FileProvider;
using CUE4Parse.MappingsProvider;
using CUE4Parse.MappingsProvider.Usmap;
using CUE4Parse.UE4.Versions;
using Newtonsoft.Json;

var root = args[0];
var usmap = args[1];
var outDir = args[2];
var filters = args.Skip(3).ToArray();

var provider = new DefaultFileProvider(root, SearchOption.AllDirectories, new VersionContainer(EGame.GAME_UE5_3), StringComparer.OrdinalIgnoreCase);
provider.MappingsContainer = new FileUsmapTypeMappingsProvider(usmap);
provider.ReadScriptData = true;
provider.Initialize();

int ok = 0, bad = 0;
foreach (var file in provider.Files.Values)
{
    if (!file.Path.EndsWith(".uasset", StringComparison.OrdinalIgnoreCase) && !file.Path.EndsWith(".umap", StringComparison.OrdinalIgnoreCase)) continue;
    if (filters.Length > 0 && !filters.Any(f => file.Path.Contains(f, StringComparison.OrdinalIgnoreCase))) continue;
    try
    {
        var package = provider.LoadPackage(file);
        var json = JsonConvert.SerializeObject(package.GetExports(), Formatting.Indented);
        var dst = Path.Combine(outDir, Path.ChangeExtension(file.Path, ".json"));
        Directory.CreateDirectory(Path.GetDirectoryName(dst)!);
        File.WriteAllText(dst, json, new UTF8Encoding(false));
        ok++;
    }
    catch (Exception e)
    {
        bad++;
        Console.Error.WriteLine($"{file.Path}: {e.GetType().Name}: {e.Message}");
    }
}
Console.WriteLine($"ok={ok} failed={bad}");
