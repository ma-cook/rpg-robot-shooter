#version 330 core

layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aTexCoord;

uniform mat4 model;
uniform mat4 lightSpaceMatrix;

out vec3 vNormal;

void main() {
    vec4 worldPos = model * vec4(aPos, 1.0);
    gl_Position = lightSpaceMatrix * worldPos;
    vNormal = mat3(transpose(inverse(model))) * aNormal;
}