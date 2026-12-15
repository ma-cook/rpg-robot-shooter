#version 330 core

#define MAX_POINT_LIGHTS 32
#define PI 3.14159265359

in vec3 FragPos;
in vec3 Normal;
in vec2 TexCoord;
in vec4 FragPosLightSpace;

uniform mat4 view;
uniform vec3 viewPos;
uniform vec3 ambientColor;
uniform float ambientIntensity;

struct DirectionalLight {
    vec3 direction;
    vec3 color;
    float intensity;
    float shadowBias;
};
uniform DirectionalLight dirLight;

struct PointLight {
    vec3 position;
    vec3 color;
    float intensity;
    float radius;
    float flicker;
};
uniform PointLight pointLights[MAX_POINT_LIGHTS];
uniform int numPointLights;

uniform sampler2D shadowMap;
uniform float nearPlane;
uniform float farPlane;

uniform vec3 albedo;
uniform float metallic;
uniform float roughness;
uniform float ao;

// Emissive objects (lights, windows)
uniform bool isEmissive;
uniform vec3 emissiveColor;
uniform float emissiveIntensity;

// Stars/sky
uniform bool isSky;

float LinearizeDepth(float depth) {
    return (2.0 * nearPlane * farPlane) / (farPlane + nearPlane - depth * (farPlane - nearPlane));
}

// VSM shadow calculation with Chebyshev inequality
float ShadowCalculation(vec4 fragPosLightSpace) {
    vec3 projCoords = fragPosLightSpace.xyz / fragPosLightSpace.w;
    projCoords = projCoords * 0.5 + 0.5;
    
    if (projCoords.z < 0.0 || projCoords.x < 0.0 || projCoords.x > 1.0 || 
        projCoords.y < 0.0 || projCoords.y > 1.0) {
        return 1.0;
    }
    
    vec2 moments = texture(shadowMap, projCoords.xy).rg;
    float depth = LinearizeDepth(projCoords.z);
    
    // Chebyshev inequality for soft shadows
    float variance = max(moments.y - (moments.x * moments.x), 0.0001);
    float d = depth - moments.x - dirLight.shadowBias;
    float p_max = variance / (variance + d * d);
    
    // PCF-like smoothing
    float shadow = 1.0 - p_max;
    
    // Contact hardening based on distance from occluder
    float pcfDepth = depth - moments.x;
    shadow *= smoothstep(0.0, 0.005, pcfDepth);
    
    return clamp(shadow, 0.0, 1.0);
}

vec3 fresnelSchlick(float cosTheta, vec3 F0) {
    return F0 + (1.0 - F0) * pow(1.0 - cosTheta, 5.0);
}

vec3 BRDF(vec3 N, vec3 V, vec3 L, vec3 F0, float roughness, float metallic) {
    vec3 H = normalize(V + L);
    
    float NdotL = max(dot(N, L), 0.0);
    float NdotV = max(dot(N, V), 0.0);
    float NdotH = max(dot(N, H), 0.0);
    float VdotH = max(dot(V, H), 0.0);
    
    // Normal Distribution Function (GGX)
    float a = roughness * roughness;
    float a2 = a * a;
    float NdotH2 = NdotH * NdotH;
    float denom = NdotH2 * (a2 - 1.0) + 1.0;
    float D = a2 / (PI * denom * denom);
    
    // Geometry Function (Smith-Schlick-GGX)
    float k = (roughness + 1.0) * (roughness + 1.0) / 8.0;
    float G_V = NdotV / (NdotV * (1.0 - k) + k);
    float G_L = NdotL / (NdotL * (1.0 - k) + k);
    float G = G_V * G_L;
    
    // Fresnel
    vec3 F = fresnelSchlick(VdotH, F0);
    
    vec3 numerator = D * G * F;
    float denominator = 4.0 * NdotV * NdotL + 0.001;
    vec3 specular = numerator / denominator;
    
    // Energy conservation
    vec3 kS = F;
    vec3 kD = vec3(1.0) - kS;
    kD *= 1.0 - metallic;
    
    return (kD / PI + specular) * NdotL;
}

void main() {
    if (isSky) {
        // Starfield background
        vec2 uv = TexCoord;
        
        // Base black sky
        vec3 color = vec3(0.0);
        
        // Static stars using hash function
        float stars = 0.0;
        for (int i = 0; i < 5; i++) {
            vec2 offset = vec2(sin(float(i) * 12.9898), cos(float(i) * 78.233)) * 43758.5453;
            vec2 p = fract(uv * vec2(200.0, 150.0) + offset);
            float star = pow(1.0 - length(p - 0.5) * 2.0, 10.0);
            stars += star * step(0.98, fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453));
        }
        
        // Add some variation
        float twinkle = 0.8 + 0.2 * sin(uv.x * 1000.0 + uv.y * 1000.0);
        color += vec3(stars * twinkle);
        
        // Very subtle atmospheric gradient near horizon
        float horizon = 1.0 - abs(uv.y - 0.5) * 2.0;
        color += vec3(0.02, 0.015, 0.01) * pow(horizon, 4.0) * 0.1;
        
        // Very distant city glow hint
        color += vec3(0.005, 0.003, 0.002) * smoothstep(0.5, 0.0, uv.y);
        
        gl_FragColor = vec4(color, 1.0);
        return;
    }
    
    if (isEmissive) {
        gl_FragColor = vec4(emissiveColor * emissiveIntensity, 1.0);
        return;
    }
    
    vec3 N = normalize(Normal);
    vec3 V = normalize(viewPos - FragPos);
    
    // F0 for dielectric/conductor mix
    vec3 F0 = mix(vec3(0.04), albedo, metallic);
    
    // Ambient
    vec3 ambient = ambientColor * ambientIntensity * albedo * (1.0 - metallic);
    vec3 Lo = ambient;
    
    // Directional light with shadows
    vec3 L = normalize(-dirLight.direction);
    float shadow = ShadowCalculation(FragPosLightSpace);
    vec3 radiance = dirLight.color * dirLight.intensity * shadow;
    Lo += BRDF(N, V, L, F0, roughness, metallic) * radiance;
    
    // Point lights
    for (int i = 0; i < numPointLights; i++) {
        vec3 lightDir = pointLights[i].position - FragPos;
        float dist = length(lightDir);
        L = lightDir / dist;
        
        // Attenuation
        float attenuation = 1.0 / (1.0 + 0.09 * dist + 0.032 * dist * dist);
        attenuation *= smoothstep(pointLights[i].radius, 0.0, dist);
        
        // Flicker
        attenuation *= 0.85 + 0.15 * pointLights[i].flicker;
        
        radiance = pointLights[i].color * pointLights[i].intensity * attenuation;
        Lo += BRDF(N, V, L, F0, roughness, metallic) * radiance;
    }
    
    // Exposure tone mapping (ACES-inspired)
    vec3 color = Lo;
    color = color / (color + vec3(1.0));
    color = pow(color, vec3(1.0 / 2.2));
    
    gl_FragColor = vec4(color, 1.0);
}