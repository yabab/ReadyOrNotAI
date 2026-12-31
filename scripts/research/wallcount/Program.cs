// Writes the solid geometry of a level, where people can stand in it and its doors, for wallcount.cpp.
// Usage: LevelSolids <paksDir> <oodleDll> <usmap> <out.bin> <umap name part> [more parts ...]
using System.Numerics;
using System.Text;
using CUE4Parse.Compression;
using CUE4Parse.Encryption.Aes;
using CUE4Parse.FileProvider;
using CUE4Parse.MappingsProvider.Usmap;
using CUE4Parse.UE4.Assets.Exports;
using CUE4Parse.UE4.Assets.Exports.Component.StaticMesh;
using CUE4Parse.UE4.Assets.Exports.StaticMesh;
using CUE4Parse.UE4.Assets.Objects;
using CUE4Parse.UE4.Objects.Core.Math;
using CUE4Parse.UE4.Objects.Core.Misc;
using CUE4Parse.UE4.Objects.UObject;
using CUE4Parse.UE4.Versions;

if (args.Length < 5) { Console.Error.WriteLine("see the header"); return 2; }
OodleHelper.Initialize(args[1]);
var provider = new DefaultFileProvider(args[0], SearchOption.TopDirectoryOnly, new VersionContainer(EGame.GAME_UE5_3), StringComparer.OrdinalIgnoreCase);
provider.MappingsContainer = new FileUsmapTypeMappingsProvider(args[2]);
provider.Initialize();
provider.SubmitKey(new FGuid(), new FAesKey(new byte[32]));
provider.LoadVirtualPaths();

// Row vectors, as Unreal has them: scale, then turn, then move.
Matrix4x4 Turn(FRotator r) {
    double p = r.Pitch * Math.PI / 180, y = r.Yaw * Math.PI / 180, l = r.Roll * Math.PI / 180;
    double sp = Math.Sin(p), cp = Math.Cos(p), sy = Math.Sin(y), cy = Math.Cos(y), sr = Math.Sin(l), cr = Math.Cos(l);
    return new Matrix4x4((float)(cp * cy), (float)(cp * sy), (float)sp, 0,
        (float)(sr * sp * cy - cr * sy), (float)(sr * sp * sy + cr * cy), (float)(-sr * cp), 0,
        (float)(-(cr * sp * cy + sr * sy)), (float)(cy * sr - cr * sp * sy), (float)(cr * cp), 0, 0, 0, 0, 1);
}
T Get<T>(UObject o, string name, T otherwise) {
    for (int i = 0; o != null && i < 6; ++i) {
        if (o.Properties.Any(p => p.Name.Text == name)) return o.GetOrDefault<T>(name, otherwise);
        try { o = o.Template?.Load(); } catch { return otherwise; }
    }
    return otherwise;
}
Matrix4x4 Local(UObject c) => Matrix4x4.CreateScale((Vector3)Vec(Get(c, "RelativeScale3D", new FVector(1, 1, 1))))
    * Turn(Get(c, "RelativeRotation", new FRotator(0, 0, 0))) * Matrix4x4.CreateTranslation(Vec(Get(c, "RelativeLocation", new FVector(0, 0, 0))));
Vector3 Vec(FVector v) => new((float)v.X, (float)v.Y, (float)v.Z);
Matrix4x4 World(UObject c) {
    var m = Local(c);
    for (int i = 0; i < 12; ++i) {
        var up = Get<FPackageIndex>(c, "AttachParent", null);
        if (up == null || up.IsNull || !up.TryLoad(out UObject parent)) break;
        c = parent; m *= Local(c);
    }
    return m;
}

var materials = new Dictionary<string, byte>();
byte Surface(UObject material) {
    if (material == null) return 0;
    var key = material.GetPathName();
    if (materials.TryGetValue(key, out var known)) return known;
    materials[key] = 0;
    byte value = 0;
    var physical = material.GetOrDefault<FPackageIndex>("PhysMaterial");
    if (physical != null && physical.TryLoad(out UObject pm)) {
        var type = pm.GetOrDefault<FName>("surfaceType").Text;
        var digits = type.LastIndexOf("SurfaceType");
        if (digits >= 0 && byte.TryParse(type.Substring(digits + 11), out var n)) value = n;
    } else if (material.GetOrDefault<FPackageIndex>("Parent") is { } parent && parent.TryLoad(out UObject above)) value = Surface(above);
    return materials[key] = value;
}

// The triangles a complex trace on the visibility channel finds, in the mesh's own space.
var meshes = new Dictionary<string, (Vector3[] verts, uint[] index, int[] section, FBoxSphereBounds bounds, byte[] surface, bool blocks)>();
bool BlocksSight(FStructFallback body) {
    if (body == null) return true;
    var enabled = body.GetOrDefault<FName>("CollisionEnabled").Text;
    if (enabled.EndsWith("NoCollision") || enabled.EndsWith("PhysicsOnly")) return false;
    var profile = body.GetOrDefault<FName>("CollisionProfileName").Text;
    if (profile is "NoCollision" or "OverlapAll" or "OverlapAllDynamic" or "InvisibleWall" or "InvisibleWallDynamic" or "Trigger" or "UI" or "OverlapOnlyPawn") return false;
    if (body.TryGetValue(out FStructFallback responses, "CollisionResponses") && responses.TryGetValue(out FStructFallback[] list, "ResponseArray"))
        foreach (var one in list)
            if (one.GetOrDefault<FName>("Channel").Text == "Visibility" && !one.GetOrDefault<FName>("Response").Text.EndsWith("Block")) return false;
    return true;
}
var none = (Array.Empty<Vector3>(), Array.Empty<uint>(), Array.Empty<int>(), default(FBoxSphereBounds), Array.Empty<byte>(), false);
(Vector3[] verts, uint[] index, int[] section, FBoxSphereBounds bounds, byte[] surface, bool blocks) Mesh(UStaticMesh mesh) {
    var key = mesh.GetPathName();
    if (meshes.TryGetValue(key, out var known)) return known;
    var made = none;
    var lod = mesh.RenderData?.LODs?.FirstOrDefault(l => l.PositionVertexBuffer?.Verts != null && l.IndexBuffer != null);
    if (lod != null) {
        var verts = lod.PositionVertexBuffer.Verts.Select(v => Vec(v)).ToArray();
        var index = new List<uint>(); var section = new List<int>();
        for (int s = 0; s < lod.Sections.Length; ++s) {
            if (!lod.Sections[s].bEnableCollision) continue;
            for (int i = 0; i < lod.Sections[s].NumTriangles * 3; ++i) index.Add((uint)lod.IndexBuffer[lod.Sections[s].FirstIndex + i]);
            for (int i = 0; i < lod.Sections[s].NumTriangles; ++i) section.Add(lod.Sections[s].MaterialIndex);
        }
        var surface = (mesh.Materials ?? Array.Empty<FPackageIndex>()).Select(m => { try { return Surface(m?.Load()); } catch { return (byte)0; } }).ToArray();
        FStructFallback body = null;
        if (mesh.BodySetup != null && mesh.BodySetup.TryLoad(out UObject setup)) setup.TryGetValue(out body, "DefaultInstance");
        made = (verts, index.ToArray(), section.ToArray(), mesh.RenderData.Bounds, surface, BlocksSight(body));
    }
    return meshes[key] = made;
}

using var file = new BinaryWriter(File.Create(args[3]));
void Text(string s) { var b = Encoding.UTF8.GetBytes(s ?? ""); file.Write((ushort)b.Length); file.Write(b); }
void V(Vector3 v) { file.Write(v.X); file.Write(v.Y); file.Write(v.Z); }
int solids = 0, places = 0, doors = 0, noMesh = 0; long triangles = 0;

foreach (var part in args.Skip(4)) {
    var level = provider.Files.Values.FirstOrDefault(f => f.Path.EndsWith(".umap") && f.NameWithoutExtension.Equals(part, StringComparison.OrdinalIgnoreCase));
    if (level == null) { Console.Error.WriteLine("no level " + part); return 1; }
    foreach (var e in provider.LoadPackage(level).GetExports()) {
        if (e.ExportType == "ThreatAwarenessActor") {
            var root = Get<FPackageIndex>(e, "RootComponent", null);
            if (root == null || !root.TryLoad(out UObject scene)) continue;
            file.Write((byte)2); V(World(scene).Translation); Text(e.GetOrDefault<FName>("OwningRoom").Text); file.Write(e.GetOrDefault<bool>("bIsOutside")); ++places;
            continue;
        }
        if (e is not UStaticMeshComponent c) continue;
        var owner = e.Outer; string ownerName = owner?.Name.Text ?? "", type = "";
        try { type = owner?.Load()?.ExportType ?? ""; } catch { }
        // Blockers of the level's own that are seen in the editor only, and pieces behind a whole door.
        bool door = type.EndsWith("Door") || type.Contains("Door_");
        if (type == "Door" && e.Name != "DoorStatic") continue;
        UStaticMesh mesh = null;
        var which = Get<FPackageIndex>(e, "StaticMesh", null);
        if (which == null || !which.TryLoad(out mesh)) { ++noMesh; continue; }
        FStructFallback body = Get<FStructFallback>(e, "BodyInstance", null);
        (Vector3[] verts, uint[] index, int[] section, FBoxSphereBounds bounds, byte[] surface, bool blocks) m;
        try { m = Mesh(mesh); } catch (Exception x) { Console.Error.WriteLine(mesh.Name + ": " + x.Message); continue; }
        bool blocks = Get(e, "bUseDefaultCollision", false) ? m.blocks : BlocksSight(body);
        if (!blocks || m.index.Length == 0) continue;
        var over = Get<FPackageIndex[]>(e, "OverrideMaterials", null);
        var surface = (byte[])m.surface.Clone();
        for (int i = 0; over != null && i < over.Length && i < surface.Length; ++i)
            if (over[i] != null && over[i].TryLoad(out UObject om)) surface[i] = Surface(om);
        var worlds = new List<Matrix4x4>();
        if (e is UInstancedStaticMeshComponent many) {
            var at = World(e);
            foreach (var one in many.PerInstanceSMData ?? Array.Empty<FInstancedStaticMeshInstanceData>()) {
                var t = one.TransformData;
                worlds.Add(Matrix4x4.CreateScale(Vec(t.Scale3D)) * Matrix4x4.CreateFromQuaternion(new Quaternion((float)t.Rotation.X, (float)t.Rotation.Y, (float)t.Rotation.Z, (float)t.Rotation.W)) * Matrix4x4.CreateTranslation(Vec(t.Translation)) * at);
            }
        } else worlds.Add(World(e));
        foreach (var at in worlds) {
            file.Write((byte)1); Text(mesh.Name); Text(type + "/" + ownerName);
            // The mesh's own box as it stands in the world: its middle and its three half sides.
            V(Vector3.Transform(Vec(m.bounds.Origin), at));
            V(Vector3.TransformNormal(new((float)m.bounds.BoxExtent.X, 0, 0), at)); V(Vector3.TransformNormal(new(0, (float)m.bounds.BoxExtent.Y, 0), at)); V(Vector3.TransformNormal(new(0, 0, (float)m.bounds.BoxExtent.Z), at));
            bool mirrored = at.GetDeterminant() < 0;
            file.Write(m.section.Length);
            for (int t = 0; t < m.section.Length; ++t) {
                file.Write(m.section[t] < surface.Length ? surface[m.section[t]] : (byte)0);
                var a = Vector3.Transform(m.verts[m.index[3 * t]], at); var b = Vector3.Transform(m.verts[m.index[3 * t + 1]], at); var d = Vector3.Transform(m.verts[m.index[3 * t + 2]], at);
                V(a); V(mirrored ? d : b); V(mirrored ? b : d);
            }
            ++solids; triangles += m.section.Length; if (type == "Door") ++doors;
        }
    }
}
file.Write((byte)0);
Console.WriteLine($"solids {solids}, triangles {triangles}, places {places}, doors {doors}, without a mesh {noMesh}");
return 0;
