module constants;

namespace constants
{
    public static const float TAU = 6.28318530718;
    public static const float PI = 3.14159265359;
    public static const float HALF_PI = 1.57079632679;

    public static const float EPSILON = 1e-6;
    /// The largest value a half float holds: a brighter color would be infinite in "SceneColor" (RGBA16_SFLOAT).
    public static const float MAX_HALF_FLOAT = 65504.0;

    public static const float GAMMA = 2.2;
    public static const float INV_GAMMA = 1.0 / GAMMA;
}
