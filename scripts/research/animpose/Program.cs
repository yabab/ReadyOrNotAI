// Print the skeleton's pose in the game's animations: one JSON object per frame asked for, with
// every joint's place and turn in component space (cm, quaternions x y z w), as the engine has
// them before any retargeting. For looking at a pose without running the game.
// Usage: AnimPose <extractedRoot> <usmap> <skeletonName> <out.json> <frames> [sequence ...]
//   frames: how many, spread evenly over the length. The extracted folder must also hold what
//   says how the keys are packed: the ACL plugin's ACLAnimBoneCompressionSettings and the engine's
//   DefaultAnimBoneCompressionSettings.
using CUE4Parse.FileProvider;
using CUE4Parse.MappingsProvider;
using CUE4Parse.MappingsProvider.Usmap;
using CUE4Parse.UE4.Assets.Exports.Animation;
using CUE4Parse.UE4.Objects.Core.Math;
using CUE4Parse.UE4.Versions;
using CUE4Parse_Conversion.Animations;
using Newtonsoft.Json;

var provider = new DefaultFileProvider(args[0], SearchOption.AllDirectories, new VersionContainer(EGame.GAME_UE5_3), StringComparer.OrdinalIgnoreCase);
provider.MappingsContainer = new FileUsmapTypeMappingsProvider(args[1]);
provider.Initialize();
provider.LoadVirtualPaths();
// Looked up as "Engine/...", found as "<root folder>/Engine/...".
provider.Files.AddFiles(provider.Files.Where(f => f.Key.Contains("/Engine/", StringComparison.OrdinalIgnoreCase))
    .ToDictionary(f => f.Key[(f.Key.IndexOf('/') + 1)..], f => f.Value));
var frames = int.Parse(args[4]);

T Load<T>(string name) where T : CUE4Parse.UE4.Assets.Exports.UObject
{
    var file = provider.Files.Values.First(f => f.Path.EndsWith("/" + name + ".uasset", StringComparison.OrdinalIgnoreCase));
    return provider.LoadPackage(file).GetExports().OfType<T>().First();
}

var skeleton = Load<USkeleton>(args[2]);
CUE4Parse_Conversion.Writers.ActorX.Structs.Animations.CAnimSequence Read(UAnimSequence sequence)
{
    try { return skeleton.ConvertAnims(sequence).Sequences[0]; }
    catch (ArgumentOutOfRangeException) { return null; }
}
var bones = skeleton.ReferenceSkeleton.FinalRefBoneInfo;
var result = new Dictionary<string, object>();
foreach (var name in args.Skip(5))
{
    var sequence = Load<UAnimSequence>(name);
    var anim = Read(sequence);
    if (anim == null) { Console.Error.WriteLine($"{name}: its keys are packed in a way this cannot read"); continue; }
    var poses = new List<object>();
    for (var f = 0; f < frames; f++)
    {
        var frame = frames == 1 ? 0f : (anim.NumFrames - 1) * (float)f / frames;
        var at = new FVector[bones.Length];
        var turn = new FQuat[bones.Length];
        for (var i = 0; i < bones.Length; i++)
        {
            var bind = skeleton.ReferenceSkeleton.FinalRefBonePose[i];
            FVector p = bind.Translation, s = bind.Scale3D;
            FQuat q = bind.Rotation;
            if (i < anim.Tracks.Count) anim.Tracks[i].GetBoneTransform(frame, anim.NumFrames, ref q, ref p, ref s);
            var parent = bones[i].ParentIndex;
            at[i] = parent < 0 ? p : at[parent] + turn[parent].RotateVector(p);
            turn[i] = parent < 0 ? q : turn[parent] * q;
        }
        poses.Add(Enumerable.Range(0, bones.Length).ToDictionary(i => bones[i].Name.Text, i => new[] {
            at[i].X, at[i].Y, at[i].Z, turn[i].X, turn[i].Y, turn[i].Z, turn[i].W }));
    }
    result[name] = new { frames = anim.NumFrames, seconds = sequence.SequenceLength, additive = sequence.AdditiveAnimType.ToString(), poses };
}
File.WriteAllText(args[3], JsonConvert.SerializeObject(result));
Console.WriteLine($"{result.Count} sequences, {bones.Length} bones");
