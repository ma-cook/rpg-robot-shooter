#version 330

// MAX_POINT_LIGHTS is rewritten at startup with the GPU's measured uniform
// block budget (see LightingSystem::init): the source below is compiled from
// memory with the largest count the driver accepts, stepping down on failure
// — there is no fallback to raylib's default (fullbright) shader. The
// on-disk value is only the manual-run default.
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

// Packed light records in a std140 uniform block: four parallel vec4 arrays
// (64 bytes per light). Uniform blocks bypass the
// MAX_FRAGMENT_UNIFORM_COMPONENTS ceiling that caps plain uniform arrays, so
// the pool scales with MAX_UNIFORM_BLOCK_SIZE instead — 512 lights fit the
// 32 KB blocks common on desktop GPUs (the GL 3.3 spec minimum of 16 KB
// still holds 256). The whole active prefix uploads with one buffer update
// per frame. Only the first numPointLights slots are read; a stray tail slot
// self-skips because its radius is 0 (distSq >= radius^2 always true).
// Interleaved record layout (64 bytes per light in std140): the CPU packs
// each light's pos/radius, color/intensity, spot direction/flicker and cone
// cosines into one contiguous 16-float record, so the block must be a struct
// array - four parallel arrays here would place the color plane after the
// whole position plane and every light would read another light's data
// (garbled colors, pools half-buried in the ground).
struct LightRecord {
    vec4 posRadius;        // xyz = position, w = radius
    vec4 colorIntensity;   // rgb = color, a = intensity
    vec4 spotDirFlicker;   // xyz = spot direction, w = flicker level
    vec4 spotCosActive;    // x = cosInner, y = cosOuter, z = invRadius, w = radiusSq
};
layout(std140) uniform LightBlock {
    LightRecord lights[MAX_POINT_LIGHTS];
};
uniform int numPointLights;

// Screen-space 16x12 tiled light culling block (std140, 16128 bytes — fits
// within the GL 3.3 spec minimum of 16 KB while halving per-tile pixel area
// vs 12x8 at 1920x1080). Each tile stores up to 20 light indices; a negative
// count marks tile overflow and falls back seamlessly to the full active prefix.
#define LIGHT_TILE_COLS 16
#define LIGHT_TILE_ROWS 12
#define LIGHT_TILE_COUNT 192
#define LIGHT_TILE_SLOTS_VEC4 5
layout(std140) uniform LightTileBlock {
    ivec4 tileCounts[48];                         // 192 counts (4 per ivec4)
    ivec4 tileIndices[LIGHT_TILE_COUNT * LIGHT_TILE_SLOTS_VEC4];
};
uniform vec2 invScreenSize;
uniform int useTiledLights;

uniform sampler2D texture0;
uniform sampler2D normalMap;
uniform int useNormalMap;
uniform float normalStrength;
uniform vec4 colDiffuse;
uniform float metallic;
uniform float roughness;
uniform float ao;

const float PI = 3.14159265359;

// Screen-space cotangent-frame normal perturbation (OpenGL 3.3, requires no
// extra vertex tangent attribute; works on both batched cubes and baked
// heightfield/building meshes).
vec3 perturbNormal(vec3 N, vec3 worldPos, vec2 uv) {
    if (useNormalMap == 0 || normalStrength <= 0.001) return N;
    vec3 mapSample = texture(normalMap, uv).xyz;
    vec3 mapN = mapSample * 2.0 - 1.0;
    // Guard against an unbound or corrupt normal map (0,0,0 -> z = -1) which
    // would otherwise invert the surface normal into the ground.
    if (mapN.z <= 0.05) return N;
    mapN.xy *= normalStrength;
    vec3 dp1 = dFdx(worldPos);
    vec3 dp2 = dFdy(worldPos);
    vec2 duv1 = dFdx(uv);
    vec2 duv2 = dFdy(uv);
    vec3 dp2perp = cross(dp2, N);
    vec3 dp1perp = cross(N, dp1);
    vec3 T = dp2perp * duv1.x + dp1perp * duv2.x;
    vec3 B = dp2perp * duv1.y + dp1perp * duv2.y;
    float maxLenSq = max(dot(T, T), dot(B, B));
    if (maxLenSq < 1e-10) return N;
    float invMax = inversesqrt(maxLenSq);
    mat3 TBN = mat3(T * invMax, B * invMax, N);
    vec3 perturbed = normalize(TBN * normalize(mapN));
    return dot(perturbed, N) > 0.05 ? perturbed : N;
}

// GGX normal distribution.
// GGX normal distribution. a2 = (roughness^2)^2 is per-fragment constant, so
// it is hoisted out of the per-light loop and passed in.
float DistributionGGX(float NdotH, float a2) {
    float d = NdotH * NdotH * (a2 - 1.0) + 1.0;
    return a2 / (PI * d * d);
}

// Schlick geometry term. k = (roughness + 1)^2 / 8 is per-fragment constant.
float GeometrySchlickGGX(float NdotX, float k) {
    return NdotX / (NdotX * (1.0 - k) + k);
}

float GeometrySmith(float NdotV, float NdotL, float k) {
    return GeometrySchlickGGX(NdotV, k) * GeometrySchlickGGX(NdotL, k);
}

vec3 fresnelSchlick(float cosTheta, vec3 F0) {
    float f = clamp(1.0 - cosTheta, 0.0, 1.0);
    float f2 = f * f;
    return F0 + (1.0 - F0) * (f2 * f2 * f);
}

float pointLightAttenuation(float dist, float radius) {
    if (dist >= radius) return 0.0;

    float attenuation = 1.0 / (1.0 + 0.09 * dist + 0.032 * dist * dist);
    attenuation *= 1.0 - smoothstep(radius * 0.75, radius, dist);
    return attenuation;
}

// Smooth collimated torch falloff for spotlights: normalized by radius so a
// long-throw headlight carries smoothly across its full reach and fades into
// an elongated patch instead of stopping sharply at a hard circle.
float spotLightAttenuation(float dist, float invRadius) {
    float nd = dist * invRadius;
    if (nd >= 1.0) return 0.0;

    float falloff = 1.0 / (1.0 + 1.15 * nd + 4.0 * nd * nd);
    float edge = 1.0 - smoothstep(0.22, 1.0, nd);
    return falloff * edge;
}

// Dual-stage cone falloff for torch spotlights: bright inner hot core easing
// into a softer wider penumbra. Omni lights (sentinel) pass through.
float spotConeFactor(vec3 L, vec3 spotDirection, float cosInner, float cosOuter) {
    if (cosOuter <= -1.5) return 1.0;
    float cosTheta = dot(-L, spotDirection);
    float outer = smoothstep(cosOuter, cosInner, cosTheta);
    float core = smoothstep(mix(cosOuter, cosInner, 0.55), min(1.0, cosInner + 0.02), cosTheta);
    return outer * (0.55 + 0.45 * core);
}

void main() {
    vec4 baseColor = useVertexColor ? VertexColor : colDiffuse;
    vec3 albedo = baseColor.rgb * texture(texture0, TexCoord).rgb;
    vec3 geomN = normalize(Normal);
    vec3 viewDelta = viewPos - FragPos;
    float fragDist = length(viewDelta);
    vec3 V = viewDelta / max(fragDist, 0.0001);
    float fogFactor = smoothstep(fogStart, fogEnd, fragDist);

    // Batched world cubes reserve alpha=0 for emissive surfaces. Material
    // meshes (robots, debris, beams) use useVertexColor=false and never take
    // this path. Emissive glows fade 4x slower through the fog than lit
    // geometry (full fade at 4x the fog distance instead of the fog line), so
    // building light fixtures, robot visors and lamp lenses read as points of
    // light across the whole district long after their surroundings have
    // faded into the night.
    if (useVertexColor && baseColor.a < 0.001) {
        gl_FragColor = vec4(mix(albedo, fogColor, fogFactor * 0.25), 1.0);
        return;
    }

    // Fog early-out: fragments beyond fogEnd resolve to pure fogColor, so skip
    // normal-map derivatives, tile lookups, and the entire PBR light loop.
    if (fogFactor >= 0.995) {
        gl_FragColor = vec4(fogColor, 1.0);
        return;
    }

    // World-space macro variation breakup for lit static world surfaces:
    // low-frequency tonal drift breaks repeating texture tile seams across
    // wide sand dunes, asphalt avenues, and tall facades at ~2 ALU ops.
    if (useVertexColor) {
        float macro = 0.92 + 0.05 * sin(FragPos.x * 0.043 + FragPos.z * 0.031)
                           + 0.04 * cos(FragPos.x * 0.017 - FragPos.z * 0.053 + FragPos.y * 0.08);
        albedo *= macro;
    }

    // Distance-gated normal perturbation: skip expensive cotangent-frame TBN +
    // normal-map texture fetch beyond 70u where micro-relief is sub-pixel in fog.
    vec3 N = geomN;
    if (fragDist < 70.0) {
        vec3 pN = perturbNormal(geomN, FragPos, TexCoord);
        float nFade = 1.0 - smoothstep(46.0, 70.0, fragDist);
        N = normalize(mix(geomN, pN, nFade));
    }

    vec3 F0 = mix(vec3(0.04), albedo, metallic);
    vec3 kD_base = (vec3(1.0) - F0) * (1.0 - metallic);
    vec3 baseDiffuse = kD_base * albedo * (1.0 / PI);

    // Per-fragment GGX constants (roughness-only): hoisted out of the light
    // loop so each light skips the pow/r² chain.
    float a = roughness * roughness;
    float a2 = a * a;
    float rk = roughness + 1.0;
    float k = (rk * rk) / 8.0;
    // Specular cutoff: beyond this fraction of a light's radius the
    // attenuation is dim enough that the GGX block is skipped and the light
    // contributes diffuse only (the dominant night-time look anyway).
    const float kSpecularRadiusFraction = 0.55;

    // Near-black night sky fill. Point lights do nearly all of the work.
    vec3 Lo = ambientColor * ambientIntensity * albedo * (1.0 - metallic);
    float NdotV = max(dot(N, V), 0.0);

    // Screen-space tiled light lookup: iterate only lights overlapping this
    // pixel's tile (falls back to all active lights if disabled or overflowed).
    int loopCount = numPointLights;
    bool useTile = false;
    int tileBase = 0;
    if (useTiledLights != 0) {
        int tx = clamp(int(gl_FragCoord.x * invScreenSize.x * float(LIGHT_TILE_COLS)),
                       0, LIGHT_TILE_COLS - 1);
        int ty = clamp(int(gl_FragCoord.y * invScreenSize.y * float(LIGHT_TILE_ROWS)),
                       0, LIGHT_TILE_ROWS - 1);
        int tileIdx = ty * LIGHT_TILE_COLS + tx;
        int tileCount = tileCounts[tileIdx >> 2][tileIdx & 3];
        if (tileCount >= 0) {
            useTile = true;
            loopCount = tileCount;
            tileBase = tileIdx * LIGHT_TILE_SLOTS_VEC4;
        }
    }

    // 2.5D radial depth slice (16 slices over [0, fogEnd]) packed in the upper
    // 16 bits of each tile entry so foreground fragments skip distant lights
    // sharing the same screen tile in 1 integer bitwise AND.
    uint fragSliceBit =
        1u << uint(clamp(int(fragDist * (16.0 / max(fogEnd, 1.0))), 0, 15) + 16);

    for (int iter = 0; iter < loopCount; iter++) {
        int i = iter;
        if (useTile) {
            int entry = tileIndices[tileBase + (iter >> 2)][iter & 3];
            if ((uint(entry) & fragSliceBit) == 0u) continue;
            i = entry & 0xFFFF;
        }
        vec4 posRadius = lights[i].posRadius;
        vec4 spotCosActive = lights[i].spotCosActive;
        vec3 offset = posRadius.xyz - FragPos;
        // Sqrt-free radius gate using precomputed radiusSq (spotCosActive.w).
        float distSq = dot(offset, offset);
        if (distSq >= spotCosActive.w) continue;
        float invDist = inversesqrt(max(distSq, 1e-8));
        float dist = distSq * invDist;

        vec3 L = offset * invDist;
        float geomNdotL = max(dot(geomN, L), 0.0);
        float NdotL = max(dot(N, L), 0.0);
        if (geomNdotL <= 0.0 && NdotL <= 0.0) continue;

        vec4 spotDirFlicker = lights[i].spotDirFlicker;
        bool isSpot = spotCosActive.y > -1.5;
        float cone = isSpot ? spotConeFactor(L, spotDirFlicker.xyz,
                                             spotCosActive.x, spotCosActive.y)
                            : 1.0;
        if (cone <= 0.0) continue;

        float baseAtten = isSpot
            ? spotLightAttenuation(dist, spotCosActive.z)
            : pointLightAttenuation(dist, posRadius.w);
        float attenuation = baseAtten * spotDirFlicker.w * cone;
        if (attenuation <= 0.0) continue;

        vec4 colorIntensity = lights[i].colorIntensity;
        vec3 radiance = colorIntensity.rgb * colorIntensity.a * attenuation;

        // Grazing-angle torch scatter: when a long spotlight skims a flat
        // street from mech height, real rough surfaces catch forward-scattered
        // light along the beam, producing an elongated elliptical pool instead
        // of dying rapidly from steep grazing NdotL.
        float effectiveNdotL = isSpot
            ? mix(NdotL, max(NdotL, 0.28), 0.55 * cone)
            : NdotL;

        // Specular cutoff: skip the ~25-instruction GGX chain beyond 90u from
        // the camera or past 0.55x the light's radius where fog & falloff
        // make specular highlights imperceptible.
        if (fragDist < 90.0 && dist < posRadius.w * kSpecularRadiusFraction) {
            vec3 H = normalize(V + L);
            float NdotH = max(dot(N, H), 0.0);
            float VdotH = max(dot(V, H), 0.0);

            float D = DistributionGGX(NdotH, a2);
            float G = GeometrySmith(NdotV, NdotL, k);
            vec3 F = fresnelSchlick(VdotH, F0);

            vec3 specular = (D * G * F) /
                            (4.0 * NdotV * NdotL + 0.001);
            vec3 kD = (vec3(1.0) - F) * (1.0 - metallic);
            Lo += (kD * albedo * (1.0 / PI)) * radiance * effectiveNdotL +
                  specular * radiance * NdotL;
        } else {
            Lo += baseDiffuse * radiance * effectiveNdotL;
        }
    }

    // Reinhard tone mapping + fast gamma (~2.0 via 1-instruction sqrt vs 6-op pow).
    vec3 color = Lo / (Lo + vec3(1.0));
    color = sqrt(max(color, vec3(0.0)));
    gl_FragColor = vec4(mix(color * ao, fogColor, fogFactor), 1.0);
}
