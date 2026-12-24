using System.Numerics;

namespace GameEngine.UnrealConverter.Math;

/// <summary>
/// Coordinate and unit conversions between Unreal Engine (left-handed, +X forward,
/// +Y right, +Z up, centimeters) and Lucia Engine (left-handed, +X right, +Y up,
/// +Z forward, meters) as well as glTF 2.0 (right-handed, +X right, +Y up, +Z toward
/// viewer / -Z forward, meters).
/// </summary>
public static class UnrealTransform
{
    public const float CmToMeters = 0.01f;
    private const float DegToRad = MathF.PI / 180.0f;

    /// <summary>
    /// Converts Unreal LH centimeters (X_fwd, Y_right, Z_up) to Lucia LH meters
    /// (X_right, Y_up, Z_fwd). This is the even cyclic permutation P = (y, z, x)
    /// with det(P) = +1 (a pure 3D rotation, no handedness flip).
    /// </summary>
    public static Vector3 PositionToLucia(float ueX, float ueY, float ueZ) =>
        new(ueY * CmToMeters, ueZ * CmToMeters, ueX * CmToMeters);

    public static Vector3 PositionToLucia(Vector3 ueCm) =>
        PositionToLucia(ueCm.X, ueCm.Y, ueCm.Z);

    /// <summary>
    /// Converts Unreal direction vector (X_fwd, Y_right, Z_up) to Lucia (X_right, Y_up, Z_fwd).
    /// </summary>
    public static Vector3 DirectionToLucia(Vector3 ueDir) =>
        new(ueDir.Y, ueDir.Z, ueDir.X);

    /// <summary>
    /// Converts Unreal non-uniform scale (sx_fwd, sy_right, sz_up) to Lucia (sx_right, sy_up, sz_fwd).
    /// </summary>
    public static Vector3 ScaleToLucia(float sx, float sy, float sz) =>
        new(sy, sz, sx);

    public static Vector3 ScaleToLucia(Vector3 ueScale) =>
        ScaleToLucia(ueScale.X, ueScale.Y, ueScale.Z);

    /// <summary>
    /// Converts an Unreal quaternion (X_fwd, Y_right, Z_up, W) to Lucia (X_right, Y_up, Z_fwd, W).
    /// Because P is a proper rotation (det(P) = +1), the quaternion similarity transform
    /// simply permutes the imaginary vector part by P: (q.y, q.z, q.x, q.w).
    /// </summary>
    public static Quaternion QuatToLucia(Quaternion ueQuat)
    {
        var q = new Quaternion(ueQuat.Y, ueQuat.Z, ueQuat.X, ueQuat.W);
        return q.LengthSquared() > 1e-12f ? Quaternion.Normalize(q) : Quaternion.Identity;
    }

    /// <summary>
    /// Converts an Unreal FRotator (Pitch=Y, Yaw=Z, Roll=X in degrees) into a Lucia quaternion.
    /// Unreal rotation composition order is Yaw(Z) * Pitch(Y) * Roll(X) in Unreal LH space:
    ///   Roll  (+X_ue) -> Lucia +Z (forward)
    ///   Pitch (+Y_ue) -> Lucia +X (right), inverted sign for left-handed positive-pitch-up
    ///   Yaw   (+Z_ue) -> Lucia +Y (up)
    /// </summary>
    public static Quaternion RotatorToLucia(float pitchDeg, float yawDeg, float rollDeg)
    {
        // Build Unreal quaternion directly using Unreal's FRotator::Quaternion() formula,
        // then apply the exact proper permutation QuatToLucia.
        float hp = (pitchDeg * DegToRad) * 0.5f;
        float hy = (yawDeg * DegToRad) * 0.5f;
        float hr = (rollDeg * DegToRad) * 0.5f;

        float sp = MathF.Sin(hp), cp = MathF.Cos(hp);
        float sy = MathF.Sin(hy), cy = MathF.Cos(hy);
        float sr = MathF.Sin(hr), cr = MathF.Cos(hr);

        // Unreal FRotator::Quaternion() convention (UE Engine/Source/Runtime/Core/Private/Math/UnrealMath.cpp)
        float qx = cr * sp * sy - sr * cp * cy;
        float qy = -cr * sp * cy - sr * cp * sy;
        float qz = cr * cp * sy - sr * sp * cy;
        float qw = cr * cp * cy + sr * sp * sy;

        return QuatToLucia(new Quaternion(qx, qy, qz, qw));
    }

    /// <summary>
    /// Converts Unreal LH centimeters (X_fwd, Y_right, Z_up) to glTF 2.0 RH meters
    /// (-Y_right, +Z_up, +X_fwd) so Lucia's ModelAssetLoadGltf default Mirror-X
    /// RH->LH conversion ((-gx, +gy, +gz) + winding flip) lands every vertex at exact
    /// Lucia LH (+Y_right, +Z_up, +X_fwd) with zero 180-degree Y rotation.
    /// Because Unreal LH front faces are CW and this reflection has det = -1, preserving
    /// the original index order (i0, i1, i2) yields outward-facing CCW glTF 2.0 triangles.
    /// </summary>
    public static Vector3 PositionToGltf(float ueX, float ueY, float ueZ) =>
        new(-ueY * CmToMeters, ueZ * CmToMeters, ueX * CmToMeters);

    public static Vector3 NormalToGltf(float nx, float ny, float nz)
    {
        var v = new Vector3(-ny, nz, nx);
        float lenSq = v.LengthSquared();
        return lenSq > 1e-12f ? Vector3.Normalize(v) : Vector3.UnitY;
    }

    public static Vector4 TangentToGltf(float tx, float ty, float tz, float w)
    {
        var v = new Vector3(-ty, tz, tx);
        float lenSq = v.LengthSquared();
        var n = lenSq > 1e-12f ? Vector3.Normalize(v) : Vector3.UnitX;
        // Reflection flips handedness sign of tangent basis
        return new Vector4(n.X, n.Y, n.Z, w < 0f ? 1f : -1f);
    }

    /// <summary>
    /// Converts an Unreal displacement delta (centimeters) into glTF 2.0 RH meters.
    /// Same linear transform as PositionToGltf.
    /// </summary>
    public static Vector3 DeltaToGltf(float dx, float dy, float dz) =>
        new(-dy * CmToMeters, dz * CmToMeters, dx * CmToMeters);

    public static Vector3 DeltaToGltf(Vector3 ueCm) =>
        DeltaToGltf(ueCm.X, ueCm.Y, ueCm.Z);

    /// <summary>
    /// Converts an Unreal quaternion (X_fwd, Y_right, Z_up, W) into a glTF 2.0 RH
    /// quaternion matching PositionToGltf's Mirror-X map M(x,y,z) = (-y, z, x) (det = -1).
    /// An axial rotation vector transforms as det(M) * M * u = (+uy, -uz, -ux).
    /// </summary>
    public static Quaternion QuatToGltf(Quaternion ueQuat)
    {
        var q = new Quaternion(ueQuat.Y, -ueQuat.Z, -ueQuat.X, ueQuat.W);
        return q.LengthSquared() > 1e-12f ? Quaternion.Normalize(q) : Quaternion.Identity;
    }

    /// <summary>
    /// Converts Unreal non-uniform scale (sx_fwd, sy_right, sz_up) to glTF (sx_right, sy_up, sz_back).
    /// </summary>
    public static Vector3 ScaleToGltf(float sx, float sy, float sz) =>
        new(sy, sz, sx);

    public static Vector3 ScaleToGltf(Vector3 ueScale) =>
        ScaleToGltf(ueScale.X, ueScale.Y, ueScale.Z);

    /// <summary>
    /// Converts an Unreal position (LH cm, X_fwd, Y_right, Z_up) to Lucia Humanoid
    /// StrandGroom character space (Y-up centimeters: X_right, Y_up, Z_front).
    /// </summary>
    public static Vector3 PositionToHumanoidCm(float ueX, float ueY, float ueZ) =>
        new(ueY, ueZ, ueX);

    /// <summary>
    /// Converts a MetaHuman / RigLogic DNA Y-up centimeter position (X_right, Y_up, Z_front)
    /// into glTF 2.0 RH meters (X_right, Y_up, Z_front * 0.01).
    /// </summary>
    public static Vector3 DnaYUpCmToGltf(float x, float y, float z, bool zUp = false, bool meters = false)
    {
        float scale = meters ? 1.0f : CmToMeters;
        // MetaHuman DNA in Z-up faces -Y (or +Y); in Y-up faces +Z (right-handed).
        return zUp
            ? new Vector3(x * scale, z * scale, -y * scale)
            : new Vector3(x * scale, y * scale, z * scale);
    }

    public static Vector3 DnaNormalToGltf(float nx, float ny, float nz, bool zUp = false)
    {
        var v = zUp ? new Vector3(nx, nz, -ny) : new Vector3(nx, ny, nz);
        return v.LengthSquared() > 1e-12f ? Vector3.Normalize(v) : Vector3.UnitY;
    }

    /// <summary>
    /// Builds a right-handed quaternion from XYZ intrinsic/extrinsic Euler angles in degrees
    /// (used for RigLogic DNA neutral joint rotations).
    /// </summary>
    public static Quaternion EulerDegToQuat(float rxDeg, float ryDeg, float rzDeg)
    {
        var qx = Quaternion.CreateFromAxisAngle(Vector3.UnitX, rxDeg * DegToRad);
        var qy = Quaternion.CreateFromAxisAngle(Vector3.UnitY, ryDeg * DegToRad);
        var qz = Quaternion.CreateFromAxisAngle(Vector3.UnitZ, rzDeg * DegToRad);
        var q = qz * qy * qx;
        return q.LengthSquared() > 1e-12f ? Quaternion.Normalize(q) : Quaternion.Identity;
    }

    /// <summary>
    /// Decomposes an Unreal row-major 4x4 transform matrix (FMatrix44d/FMatrix44f in UE LH cm,
    /// where row 3 is translation and rows 0..2 are scaled UE X/Y/Z axes) plus an optional
    /// UE cm translation origin into Lucia LH meters (position, rotation, scale).
    /// </summary>
    public static void DecomposeUeMatrixToLucia(
        ReadOnlySpan<double> m16,
        Vector3 originUeCm,
        out Vector3 position,
        out Quaternion rotation,
        out Vector3 scale)
    {
        // Row 3 = UE cm translation
        position = PositionToLucia(
            (float)m16[12] + originUeCm.X,
            (float)m16[13] + originUeCm.Y,
            (float)m16[14] + originUeCm.Z);

        var r0 = new Vector3((float)m16[0], (float)m16[1], (float)m16[2]);
        var r1 = new Vector3((float)m16[4], (float)m16[5], (float)m16[6]);
        var r2 = new Vector3((float)m16[8], (float)m16[9], (float)m16[10]);

        float sx = r0.Length();
        float sy = r1.Length();
        float sz = r2.Length();

        if (sx < 1e-6f) sx = 1f;
        if (sy < 1e-6f) sy = 1f;
        if (sz < 1e-6f) sz = 1f;

        var u0 = r0 / sx;
        var u1 = r1 / sy;
        var u2 = r2 / sz;

        // Ensure proper rotation (det > 0) by folding any reflection into scale
        if (Vector3.Dot(Vector3.Cross(u0, u1), u2) < 0f)
        {
            sx = -sx;
            u0 = -u0;
        }

        scale = ScaleToLucia(sx, sy, sz);

        // Similarity transform R_lucia = P * R_ue * P^-1 under P(x,y,z) = (y,z,x):
        //   Row 0 (Lucia +X = UE +Y) = P(u1)
        //   Row 1 (Lucia +Y = UE +Z) = P(u2)
        //   Row 2 (Lucia +Z = UE +X) = P(u0)
        var rotMat = new Matrix4x4(
            u1.Y, u1.Z, u1.X, 0f,
            u2.Y, u2.Z, u2.X, 0f,
            u0.Y, u0.Z, u0.X, 0f,
            0f,   0f,   0f,   1f);

        var q = Quaternion.CreateFromRotationMatrix(rotMat);
        rotation = q.LengthSquared() > 1e-12f ? Quaternion.Normalize(q) : Quaternion.Identity;
    }

    /// <summary>
    /// Approximates blackbody color temperature in Kelvin (e.g., Unreal DirectionalLight
    /// Temperature = 6500K) as normalized linear RGB in [0, 1].
    /// </summary>
    public static Vector3 KelvinToLinearRgb(float kelvin)
    {
        float t = System.Math.Clamp(kelvin, 1500f, 15000f) / 100f;
        float r, g, b;
        if (t <= 66f)
        {
            r = 1f;
            g = System.Math.Clamp((99.4708025861f * MathF.Log(t) - 161.1195681661f) / 255f, 0f, 1f);
            b = t <= 19f ? 0f : System.Math.Clamp((138.5177312231f * MathF.Log(t - 10f) - 305.0447927307f) / 255f, 0f, 1f);
        }
        else
        {
            r = System.Math.Clamp((329.698727446f * MathF.Pow(t - 60f, -0.1332047592f)) / 255f, 0f, 1f);
            g = System.Math.Clamp((288.1221695283f * MathF.Pow(t - 60f, -0.0755148492f)) / 255f, 0f, 1f);
            b = 1f;
        }
        return new Vector3(r, g, b);
    }
}
