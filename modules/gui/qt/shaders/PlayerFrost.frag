// SPDX-License-Identifier: GPL-2.0-or-later
#version 440

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(binding = 0, std140) uniform Params
{
    mat4 qt_Matrix;
    float qt_Opacity;
    vec4 tint;
    vec4 fallback;
    vec4 outline;
    vec2 bounds;
    float corner;
    float outlineWidth;
    float opticalBand;
    float opticalDisplacement;
    float opticalHighlight;
    float strength;
    vec2 sourceOrigin;
    vec2 sourceRight;
    vec2 sourceDown;
};
layout(binding = 1) uniform sampler2D source;

void main()
{
    vec2 p = qt_TexCoord0 * bounds;
    float r = min(corner, min(bounds.x, bounds.y) * 0.5);
    vec2 centered = p - 0.5 * bounds;
    vec2 q = abs(centered) - 0.5 * bounds + r;
    float distanceToEdge = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
    float aa = max(fwidth(distanceToEdge), 0.5);
    float coverage = 1.0 - smoothstep(-0.5 * aa, 0.5 * aa, distanceToEdge);
    vec2 sampleAt = qt_TexCoord0;
    float specular = 0.0;
    if (opticalBand > 0.0)
    {
        // The derivative of the rounded box gives a continuous normal along
        // its outer arc. Keep the center of even compact surfaces undistorted.
        vec2 curve = max(q, vec2(0.0));
        float outside = length(curve);
        vec2 axis = q.x > q.y ? vec2(1.0, 0.0) : vec2(0.0, 1.0);
        vec2 outward = sign(centered) * (outside > 0.0 ? curve / outside : axis);
        float band = min(opticalBand, 0.25 * min(bounds.x, bounds.y));
        float bevel = 1.0 - smoothstep(0.0, band, -distanceToEdge);
        sampleAt -= outward * (opticalDisplacement * bevel * bevel) / bounds;
        float light = max(0.0, dot(outward, vec2(-0.6, -0.8)));
        specular = opticalHighlight * bevel * bevel * light;
    }
    vec2 uv = sourceOrigin + sampleAt.x * sourceRight + sampleAt.y * sourceDown;
    vec4 scene = vec4(0.0);
    if (all(greaterThanEqual(uv, vec2(0.0))) && all(lessThanEqual(uv, vec2(1.0))))
        scene = texture(source, uv);
    // QML color uniforms and the captured scene are premultiplied.
    vec3 glass = tint.rgb * scene.a + scene.rgb * (1.0 - tint.a)
                 + fallback.rgb * (1.0 - scene.a);
    glass = mix(fallback.rgb, glass, strength);
    float rim = smoothstep(-outlineWidth - 0.5 * aa, -outlineWidth + 0.5 * aa, distanceToEdge);
    vec3 color = outline.rgb * rim + glass * (1.0 - outline.a * rim);
    color = mix(color, vec3(1.0), specular * (1.0 - rim));
    fragColor = vec4(color, 1.0) * coverage * qt_Opacity;
}
