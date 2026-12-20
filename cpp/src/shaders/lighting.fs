#version 330

#define MAX_POINT_LIGHTS 64

in vec3 FragPos;
in vec3 Normal;
in vec2 TexCoord;
in vec4 VertexColor;

uniform vec3 viewPos;
uniform vec3 ambientColor;
uniform float ambientIntensity;
uniform bool useVertexColor;

// Distance fog: clear near, fully opaque at fogEnd (matching the black sky
// so fully-fogged geometry reads as not drawn). Applies to lit AND emissive
// fragments so distant windows/lamps fade out with their buildings.
uniform vec3 fogColor;
uniform float fogStart;
uniform float fogEnd;

struct PointLight {
    vec3 position;
    vec3 color;
    float intensity;
    float radius;
    float flicker;
    bool active;
    // Spot cone (headlights). spotCosOuter <= -1.5 marks an omni light —
    // every non-headlight light uses that sentinel and skips the cone test.
    vec3 spotDirection;
    float spotCosInner;
    float spotCosOuter;
};

uniform PointLight pointLights[MAX_POINT_LIGHTS];
uniform int numPointLights;

uniform sampler2D texture0;
uniform vec4 colDiffuse;
uniform float metallic;
uniform float roughness;
uniform float ao;

const float PI = 3.14159265359;

// GGX normal distribution.
float DistributionGGX(vec3 N, vec3 H, float roughnessValue) {
    float a = roughnessValue * roughnessValue;
    float a2 = a * a;
    float NdotH = max(dot(N, H), 0.0);
    float d = NdotH * NdotH * (a2 - 1.0) + 1.0;
    return a2 / (PI * d * d);
}

float GeometrySchlickGGX(float NdotV, float roughnessValue) {
    float r = roughnessValue + 1.0;
    float k = (r * r) / 8.0;
    return NdotV / (NdotV * (1.0 - k) + k);
}

float GeometrySmith(vec3 N, vec3 V, vec3 L, float roughnessValue) {
    return GeometrySchlickGGX(max(dot(N, V), 0.0), roughnessValue) *
           GeometrySchlickGGX(max(dot(N, L), 0.0), roughnessValue);
}

vec3 fresnelSchlick(float cosTheta, vec3 F0) {
    return F0 + (1.0 - F0) * pow(1.0 - cosTheta, 5.0);
}

float pointLightAttenuation(float dist, float radius) {
    if (dist >= radius) return 0.0;

    float attenuation = 1.0 / (1.0 + 0.09 * dist + 0.032 * dist * dist);
    attenuation *= 1.0 - smoothstep(radius * 0.75, radius, dist);
    return attenuation;
}

// Cone falloff for spot lights: 1 inside the hot core (cosInner), easing to 0
// at the soft outer edge (cosOuter). Omni lights (sentinel) pass through.
float spotConeFactor(vec3 L, vec3 spotDirection, float cosInner, float cosOuter) {
    if (cosOuter <= -1.5) return 1.0;
    float cosTheta = dot(-L, normalize(spotDirection));
    return smoothstep(cosOuter, cosInner, cosTheta);
}

void main() {
    vec4 baseColor = useVertexColor ? VertexColor : colDiffuse;
    vec3 albedo = baseColor.rgb * texture(texture0, TexCoord).rgb;
    vec3 N = normalize(Normal);
    vec3 V = normalize(viewPos - FragPos);
    float fogFactor = smoothstep(fogStart, fogEnd, length(viewPos - FragPos));

    // Batched world cubes reserve alpha=0 for emissive surfaces. Material
    // meshes (robots, debris, beams) use useVertexColor=false and never take
    // this path.
    if (useVertexColor && baseColor.a < 0.001) {
        gl_FragColor = vec4(mix(albedo, fogColor, fogFactor), 1.0);
        return;
    }

    vec3 F0 = mix(vec3(0.04), albedo, metallic);

    // Near-black night sky fill. Point lights do nearly all of the work.
    vec3 Lo = ambientColor * ambientIntensity * albedo * (1.0 - metallic);
    float NdotV = max(dot(N, V), 0.0);

    for (int i = 0; i < numPointLights; i++) {
        if (!pointLights[i].active) continue;

        vec3 offset = pointLights[i].position - FragPos;
        float dist = length(offset);
        if (dist >= pointLights[i].radius) continue;

        vec3 L = offset / max(dist, 0.0001);
        float NdotL = max(dot(N, L), 0.0);
        if (NdotL <= 0.0) continue;

        float attenuation =
            pointLightAttenuation(dist, pointLights[i].radius) * pointLights[i].flicker;
        attenuation *= spotConeFactor(L, pointLights[i].spotDirection,
                                      pointLights[i].spotCosInner,
                                      pointLights[i].spotCosOuter);
        vec3 radiance = pointLights[i].color * pointLights[i].intensity * attenuation;

        vec3 H = normalize(V + L);
        float NdotH = max(dot(N, H), 0.0);
        float VdotH = max(dot(V, H), 0.0);

        float D = DistributionGGX(N, H, roughness);
        float G = GeometrySmith(N, V, L, roughness);
        vec3 F = fresnelSchlick(VdotH, F0);

        vec3 specular = (D * G * F) /
                        (4.0 * NdotV * NdotL + 0.001);
        vec3 kD = (vec3(1.0) - F) * (1.0 - metallic);

        Lo += (kD * albedo / PI + specular) * radiance * NdotL;
    }

    // ACES-inspired tone mapping and gamma correction.
    vec3 color = Lo;
    color = color / (color + vec3(1.0));
    color = pow(color, vec3(1.0 / 2.2));
    gl_FragColor = vec4(mix(color * ao, fogColor, fogFactor), 1.0);
}
