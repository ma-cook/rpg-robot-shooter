#version 330

layout(location = 0) in vec3 vertexPosition;
layout(location = 1) in vec2 vertexTexCoord;
layout(location = 2) in vec3 vertexNormal;
layout(location = 3) in vec4 vertexColor;

in mat4 instanceTransform;

uniform mat4 matView;
uniform mat4 matProjection;

out vec3 FragPos;
out vec3 Normal;
out vec2 TexCoord;
out vec4 VertexColor;

void main() {
    vec4 worldPos = instanceTransform * vec4(vertexPosition, 1.0);
    FragPos = worldPos.xyz;
    Normal = mat3(instanceTransform) * vertexNormal;
    TexCoord = vertexTexCoord;
    VertexColor = vertexColor;
    gl_Position = matProjection * matView * worldPos;
}
