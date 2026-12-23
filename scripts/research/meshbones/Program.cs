// Print where each extracted skeletal mesh's muzzle bone, muzzle sockets and bounds sit
// relative to the mesh origin (reference pose, component space, cm), as one JSON object.
// Usage: MeshBones <extractedRoot> <usmap>
using CUE4Parse.FileProvider;
using CUE4Parse.MappingsProvider;
using CUE4Parse.MappingsProvider.Usmap;
using CUE4Parse.UE4.Assets.Exports.Animation;
using CUE4Parse.UE4.Assets.Exports.SkeletalMesh;
using CUE4Parse.UE4.Versions;
using Newtonsoft.Json;

var provider = new DefaultFileProvider(args[0], SearchOption.AllDirectories, new VersionContainer(EGame.GAME_UE5_3), StringComparer.OrdinalIgnoreCase);
provider.MappingsContainer = new FileUsmapTypeMappingsProvider(args[1]);
provider.Initialize();

var result = new SortedDictionary<string, object>();
foreach (var file in provider.Files.Values)
{
    if (!file.Path.EndsWith(".uasset", StringComparison.OrdinalIgnoreCase)) continue;
    foreach (var export in provider.LoadPackage(file).GetExports())
    {
        if (export is not USkeletalMesh mesh) continue;
        var skeleton = mesh.ReferenceSkeleton;
        var count = skeleton.FinalRefBoneInfo.Length;
        var position = new double[count][];
        var rotation = new double[count][];
        var bones = new List<object>();
        for (var i = 0; i < count; i++)
        {
            var info = skeleton.FinalRefBoneInfo[i];
            var pose = skeleton.FinalRefBonePose[i];
            double[] local = { pose.Translation.X, pose.Translation.Y, pose.Translation.Z };
            double[] turn = { pose.Rotation.X, pose.Rotation.Y, pose.Rotation.Z, pose.Rotation.W };
            var parent = info.ParentIndex;
            if (parent < 0)
            {
                position[i] = local;
                rotation[i] = turn;
            }
            else
            {
                var moved = Rotate(rotation[parent], local);
                position[i] = new[] { position[parent][0] + moved[0], position[parent][1] + moved[1], position[parent][2] + moved[2] };
                rotation[i] = Multiply(rotation[parent], turn);
            }
            bones.Add(new
            {
                name = info.Name.Text,
                parent,
                pos = position[i].Select(v => Math.Round(v, 3)).ToArray(),
                scale = new[] { pose.Scale3D.X, pose.Scale3D.Y, pose.Scale3D.Z }
            });
        }

        var sockets = new List<object>();
        void Add(IEnumerable<CUE4Parse.UE4.Objects.UObject.FPackageIndex> list, string from)
        {
            if (list == null) return;
            foreach (var index in list)
            {
                if (index == null || !index.TryLoad(out var loaded) || loaded is not USkeletalMeshSocket socket) continue;
                var bone = -1;
                for (var i = 0; i < count; i++)
                    if (skeleton.FinalRefBoneInfo[i].Name.Text == socket.BoneName.Text) bone = i;
                double[] where = null;
                if (bone >= 0)
                {
                    var moved = Rotate(rotation[bone], new double[] { socket.RelativeLocation.X, socket.RelativeLocation.Y, socket.RelativeLocation.Z });
                    where = new[] { Math.Round(position[bone][0] + moved[0], 3), Math.Round(position[bone][1] + moved[1], 3), Math.Round(position[bone][2] + moved[2], 3) };
                }
                sockets.Add(new { name = socket.SocketName.Text, bone = socket.BoneName.Text, pos = where, from });
            }
        }
        Add(mesh.Sockets, "mesh");
        if (mesh.Skeleton != null && mesh.Skeleton.TryLoad(out var loadedSkeleton) && loadedSkeleton is USkeleton usk)
            Add(usk.Sockets, "skeleton");

        var bounds = mesh.ImportedBounds;
        result[file.Path] = new
        {
            bones,
            sockets,
            origin = new[] { bounds.Origin.X, bounds.Origin.Y, bounds.Origin.Z },
            extent = new[] { bounds.BoxExtent.X, bounds.BoxExtent.Y, bounds.BoxExtent.Z }
        };
    }
}
Console.WriteLine(JsonConvert.SerializeObject(result, Formatting.Indented));

static double[] Multiply(double[] a, double[] b) => new[]
{
    a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1],
    a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
    a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3],
    a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]
};

static double[] Rotate(double[] q, double[] v)
{
    double[] t = { 2 * (q[1] * v[2] - q[2] * v[1]), 2 * (q[2] * v[0] - q[0] * v[2]), 2 * (q[0] * v[1] - q[1] * v[0]) };
    return new[]
    {
        v[0] + q[3] * t[0] + q[1] * t[2] - q[2] * t[1],
        v[1] + q[3] * t[1] + q[2] * t[0] - q[0] * t[2],
        v[2] + q[3] * t[2] + q[0] * t[1] - q[1] * t[0]
    };
}
