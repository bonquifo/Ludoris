#version 440

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec2 uv;

layout(location = 0) out vec3 vNormal;
layout(location = 1) out vec3 vWorld;
layout(location = 2) out vec2 vUv;

layout(std140, binding = 0) uniform Frame {
    mat4 viewProj;
    vec4 eye;
    vec4 keyDirection;
    vec4 rimDirection;
    vec4 sky;
    vec4 ground;
    vec4 clock;      // x: seconds
} frame;

layout(std140, binding = 1) uniform Item {
    vec4 offset;     // xyz: a hovered part's lift
    vec4 color;      // rgb, a: opacity
    vec4 glow;       // rgb, a: strength
    vec4 style;      // x: 0 lit, 1 moving pulses, 2 shadow, 3 line, 4 dashed; y: speed; z: spacing
} item;

void main()
{
    vec3 world = position + item.offset.xyz;
    vNormal = normal;
    vWorld = world;
    vUv = uv;
    gl_Position = frame.viewProj * vec4(world, 1.0);
}
