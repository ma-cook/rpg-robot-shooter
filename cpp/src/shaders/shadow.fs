#version 330 core

in vec3 vNormal;

layout(location = 0) out vec2 fragDepth;

uniform float nearPlane;
uniform float farPlane;

void main() {
    float depth = gl_FragCoord.z;
    // VSM: store depth and depth^2 for variance calculation
    fragDepth = vec2(depth, depth * depth);
}