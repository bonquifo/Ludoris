#version 440

layout(location = 0) in vec3 vNormal;
layout(location = 1) in vec3 vWorld;
layout(location = 2) in vec2 vUv;

layout(location = 0) out vec4 outColor;

layout(std140, binding = 0) uniform Frame {
    mat4 viewProj;
    vec4 eye;
    vec4 keyDirection;
    vec4 rimDirection;
    vec4 sky;
    vec4 ground;
    vec4 clock;
} frame;

layout(std140, binding = 1) uniform Item {
    vec4 offset;
    vec4 color;
    vec4 glow;
    vec4 style;
} item;

// Colours leave premultiplied by their opacity.
void main()
{
    int kind = int(item.style.x + 0.5);
    if (kind == 2) {
        float across = 1.0 - smoothstep(0.55, 1.0, abs(vUv.x));
        float along = 1.0 - smoothstep(0.55, 1.0, abs(vUv.y));
        float a = across * along * item.color.a;
        outColor = vec4(item.color.rgb * a, a);
        return;
    }
    if (kind == 3) {
        outColor = vec4(item.color.rgb * item.color.a, item.color.a);
        return;
    }
    if (kind == 4 && fract(vUv.x / 14.0) > 0.55)
        discard;

    vec3 n = normalize(vNormal);
    vec3 view = normalize(frame.eye.xyz - vWorld);
    if (dot(n, view) < 0.0)
        n = -n;
    vec3 key = normalize(frame.keyDirection.xyz);
    vec3 hemisphere = mix(frame.ground.rgb, frame.sky.rgb, n.y * 0.5 + 0.5);
    float diffuse = max(dot(n, key), 0.0) * 0.75;
    float rim = pow(1.0 - max(dot(n, view), 0.0), 3.0) * max(dot(n, normalize(frame.rimDirection.xyz)), 0.0);
    float gloss = pow(max(dot(reflect(-key, n), view), 0.0), 28.0) * 0.16;
    vec3 rgb = item.color.rgb * (hemisphere + vec3(diffuse)) + rim * vec3(0.20, 0.26, 0.32) + vec3(gloss)
             + item.glow.rgb * item.glow.a;
    if (kind == 1 && item.style.z > 0.0) {
        float p = fract(vUv.x / item.style.z - frame.clock.x * item.style.y);
        float pulse = smoothstep(0.0, 0.10, p) * (1.0 - smoothstep(0.18, 0.42, p));
        rgb += item.glow.rgb * pulse * 1.1 + vec3(pulse * 0.12);
    }
    outColor = vec4(rgb * item.color.a, item.color.a);
}
