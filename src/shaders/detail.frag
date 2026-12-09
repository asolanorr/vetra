#version 440

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform Parameters {
    mat4 qt_Matrix;
    float qt_Opacity;
    vec2 sourceSize;
    float upscale;
    float sharpness;
};
layout(binding = 1) uniform sampler2D source;

vec4 cubicWeights(float t)
{
    float t2 = t * t;
    float t3 = t2 * t;
    return vec4(-0.5 * t + t2 - 0.5 * t3,
                1.0 - 2.5 * t2 + 1.5 * t3,
                0.5 * t + 2.0 * t2 - 1.5 * t3,
               -0.5 * t2 + 0.5 * t3);
}

vec3 bicubic(vec2 uv)
{
    vec2 pixel = uv * sourceSize - 0.5;
    vec2 base = floor(pixel) + 0.5;
    vec4 wx = cubicWeights(fract(pixel.x));
    vec4 wy = cubicWeights(fract(pixel.y));

    // Let the texture unit combine the middle two taps on each axis.
    vec3 xw = vec3(wx.x, wx.y + wx.z, wx.w);
    vec3 yw = vec3(wy.x, wy.y + wy.z, wy.w);
    vec3 x = (base.x + vec3(-1.0, wx.z / xw.y, 2.0)) / sourceSize.x;
    vec3 y = (base.y + vec3(-1.0, wy.z / yw.y, 2.0)) / sourceSize.y;
    vec3 rgb = vec3(0.0);
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col)
            rgb += texture(source, vec2(x[col], y[row])).rgb * xw[col] * yw[row];
    return rgb;
}

void main()
{
    vec2 uv = qt_TexCoord0;
    vec2 stepSize = 1.0 / sourceSize;
    vec3 center = texture(source, uv).rgb;
    vec3 left = texture(source, uv - vec2(stepSize.x, 0.0)).rgb;
    vec3 right = texture(source, uv + vec2(stepSize.x, 0.0)).rgb;
    vec3 top = texture(source, uv - vec2(0.0, stepSize.y)).rgb;
    vec3 bottom = texture(source, uv + vec2(0.0, stepSize.y)).rgb;
    vec3 low = min(center, min(min(left, right), min(top, bottom)));
    vec3 high = max(center, max(max(left, right), max(top, bottom)));

    vec3 rgb = upscale > 0.5 ? clamp(bicubic(uv), low, high) : center;
    float detail = dot(center - 0.25 * (left + right + top + bottom),
                       vec3(0.2126, 0.7152, 0.0722));
    fragColor = vec4(clamp(rgb + 2.0 * sharpness * detail, max(low - 0.03 * sharpness, 0.0),
                           min(high + 0.03 * sharpness, 1.0)), 1.0) * qt_Opacity;
}
