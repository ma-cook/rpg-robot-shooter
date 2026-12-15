#version 330 core

#define MAX_POINT_LIGHTS 512

in vec3 FragPos;
in vec3 Normal;
in vec2 TexCoord;

uniform mat4 view;
uniform vec3 viewPos;
uniform vec3 ambientColor;
uniform float ambientIntensity;

struct PointLight {
    vec3 position;
    vec3 color;
    float intensity;
    float radius;
    float flicker;
    bool active;
};

uniform PointLight pointLights[64];
uniform int numPointLights;

uniform vec3 albedo;
uniform float metallic;
uniform float roughness;
uniform float ao;

uniform bool isEmissive;
uniform vec3 emissiveColor;
uniform float emissiveIntensity;

const float PI = 3.14159265359;

float LinearizeDepth(float depth) {
    return depth;
}

// GGX Normal Distribution Function
float DistributionGGX(vec3 N, vec3 H, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float NdotH = max(dot(N, H), 0.0);
    float NdotH2 = NdotH * NdotH;
    
    float denom = (NdotH2 * (a2 - 1.0) + 1.0);
    denom = PI * denom * denom;
    
    return a2 / denom;
}

// Schlick-GGX Geometry Function
float GeometrySchlickGGX(float NdotV, float roughness) {
    float r = (roughness + 1.0);
    float k = (r * r) / 8.0;
    
    return NdotV / (NdotV * (1.0 - k) + k);
}

float GeometrySmith(vec3 N, vec3 V, vec3 L, float roughness) {
    float NdotV = max(dot(N, V), 0.0);
    float NdotL = max(dot(N, L), 0.0);
    float ggx1 = GeometrySchlickGGX(NdotV, roughness);
    float ggx2 = GeometrySchlickGGX(NdotL, roughness);
    
    return ggx1 * ggx2;
}

vec3 fresnelSchlick(float cosTheta, vec3 F0) {
    return F0 + (1.0 - F0) * pow(1.0 - cosTheta, 5.0);
}

float pointLightAttenuation(vec3 lightPos, vec3 fragPos, float radius) {
    float distance = length(lightPos - fragPos);
    if (distance > radius) return 0.0;
    
    // Quadratic attenuation with smooth falloff
    float attenuation = 1.0 / (1.0 + 0.09 * distance + 0.032 * distance * distance);
    // Smooth cutoff at radius
    attenuation *= smoothstep(radius, radius * 0.8, distance);
    return attenuation;
}

void main() {
    vec3 N = normalize(Normal);
    vec3 V = normalize(viewPos - FragPos);
    
    // Emissive objects (lasers, glowing windows)
    if (isEmissive) {
        gl_FragColor = vec4(emissiveColor * emissiveIntensity, 1.0);
        return;
    }
    
    // Base material properties
    vec3 F0 = mix(vec3(0.04), albedo, metallic);
    
    // Ambient lighting (very minimal)
    vec3 ambient = ambientColor * ambientIntensity * albedo * (1.0 - metallic);
    vec3 Lo = ambient;
    
    // Point lights
    for (int i = 0; i < numPointLights; i++) {
        if (!pointLights[i].active) continue;
        
        vec3 L = normalize(pointLights[i].position - FragPos);
        vec3 H = normalize(V + L);
        
        float distance = length(pointLights[i].position - FragPos);
        if (distance > pointLights[i].radius) continue;
        
        float NdotL = max(dot(N, L), 0.0);
        if (NdotL <= 0.0) continue;
        
        // Attenuation
        float attenuation = pointLightAttenuation(pointLights[i].position, FragPos, pointLights[i].radius);
        attenuation *= pointLights[i].flicker;
        
        vec3 radiance = pointLights[i].color * pointLights[i].intensity * attenuation;
        
        // Cook-Torrance BRDF
        float NdotV = max(dot(N, V), 0.0);
        float NdotH = max(dot(N, H), 0.0);
        float VdotH = max(dot(V, H), 0.0);
        
        float roughnessVal = roughness;
        float metallicVal = metallic;
        
        // NDF
        float a = roughnessVal * roughnessVal;
        float a2 = a * a;
        float NdotH2 = NdotH * NdotH;
        float denom = NdotH2 * (a2 - 1.0) + 1.0;
        float D = a2 / (PI * denom * denom);
        
        // Geometry
        float k = (roughnessVal + 1.0) * (roughnessVal + 1.0) / 8.0;
        float G_V = max(dot(N, V), 0.0) / (max(dot(N, V), 0.0) * (1.0 - k) + k);
        float G_L = max(dot(N, L), 0.0) / (max(dot(N, L), 0.0) * (1.0 - k) + k);
        float G = G_V * G_L;
        
        // Fresnel
        vec3 F = fresnelSchlick(VdotH, F0);
        
        vec3 numerator = D * G * F;
        float denominator = 4.0 * max(dot(N, V), 0.0) * max(dot(N, L), 0.0) + 0.001;
        vec3 specular = numerator / denominator;
        
        vec3 kS = F;
        vec3 kD = vec3(1.0) - kS;
        kD *= 1.0 - metallic;
        
        Lo += (kD * albedo / PI + specular) * radiance * max(dot(N, L), 0.0);
    }
    
    // Tone mapping (ACES-inspired)
    vec3 color = Lo;
    color = color / (color + vec3(1.0));
    color = pow(color, vec3(1.0 / 2.2));
    
    gl_FragColor = vec4(color, 1.0);
}