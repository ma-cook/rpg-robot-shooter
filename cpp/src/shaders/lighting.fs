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
uniform int useVertexColor;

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

// Screen-space 16x12 tiled light culling block (std140, 9984 bytes — fits
// comfortably in the GL 3.3 16 KB UBO budget). Each tile stores up to 12
// highest-priority/nearest light indices for tight GPU fragment loop bounds.
#define LIGHT_TILE_COLS 16
#define LIGHT_TILE_ROWS 12
#define LIGHT_TILE_COUNT 192
#define LIGHT_TILE_SLOTS_VEC4 3
layout(std140) uniform LightTileBlock {
    ivec4 tileCounts[48];                         // 192 counts (4 per ivec4)
    ivec4 tileIndices[LIGHT_TILE_COUNT * LIGHT_TILE_SLOTS_VEC4];
};
uniform vec2 invScreenSize;
uniform int useTiledLights;

// Real-time depth shadow atlas for robot cone spotlights (3x3 tiles in a
// 1024x1024 depth texture -> up to 9 simultaneous shadow-casting robot beams
// so headlights never bleed through buildings, walls, pillars, or floors).
#define MAX_SPOT_SHADOWS 9
layout(std140) uniform SpotShadowBlock {
    mat4 spotLightVP[MAX_SPOT_SHADOWS];
    vec4 spotAtlasRect[MAX_SPOT_SHADOWS];  // xy = tile min UV, zw = tile UV size
};
uniform sampler2D spotShadowAtlas;
uniform int useSpotShadows;
uniform vec2 spotShadowTexelSize;

uniform sampler2D texture0;
uniform sampler2D normalMap;
uniform int useNormalMap;
uniform float normalStrength;
uniform vec4 colDiffuse;
uniform float metallic;
uniform float roughness;
uniform float ao;

const float PI = 3.14159265359;

// Fast branchless analytic TBN normal perturbation (0 screen-space derivatives,
// 0 cross-products). Works on all world-aligned wall, floor, road, and roof
// surfaces at ~4 ALU ops instead of ~18 ALU ops + 4 dFdx/dFdy calls.
vec3 perturbNormal(vec3 N, vec2 uv) {
    if (useNormalMap == 0 || normalStrength <= 0.001) return N;
    vec3 mapN = texture(normalMap, uv).xyz * 2.0 - 1.0;
    // Guard against an unbound or corrupt normal map (0,0,0 -> z = -1).
    if (mapN.z <= 0.05) return N;
    mapN.xy *= normalStrength;
    vec3 T;
    vec3 B;
    if (abs(N.y) > 0.5) {
        T = vec3(1.0, 0.0, 0.0);
        B = vec3(0.0, 0.0, N.y > 0.0 ? 1.0 : -1.0);
    } else {
        float invH = inversesqrt(max(N.x * N.x + N.z * N.z, 1e-6));
        T = vec3(-N.z * invH, 0.0, N.x * invH);
        B = vec3(0.0, 1.0, 0.0);
    }
    vec3 perturbed = normalize(T * mapN.x + B * mapN.y + N * mapN.z);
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

float pointLightAttenuation(float dist, float distSq, float invRadius) {
    float nd = dist * invRadius;
    if (nd >= 1.0) return 0.0;

    float inv = 1.0 / (1.0 + 0.09 * dist + 0.032 * distSq);
    float edge = 1.0 - nd * nd;
    return inv * edge * edge;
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

// 4-tap PCF depth shadow lookup into the 3x3 spotlight shadow atlas so robot
// cone lights are cleanly blocked by buildings, walls, pillars, and objects.
float sampleSpotShadow(int slot, vec3 worldPos, vec3 geomN, vec3 L) {
    float slope = 1.0 - clamp(dot(geomN, L), 0.0, 1.0);
    vec3 biasedPos = worldPos + geomN * (0.06 + 0.16 * slope) + L * 0.05;
    vec4 clip = spotLightVP[slot] * vec4(biasedPos, 1.0);
    if (clip.w <= 0.001) return 1.0;
    vec3 ndc = clip.xyz / clip.w;
    vec2 uv = ndc.xy * 0.5 + 0.5;
    if (uv.x <= 0.002 || uv.x >= 0.998 || uv.y <= 0.002 || uv.y >= 0.998 ||
        ndc.z <= -1.0 || ndc.z >= 1.0) {
        return 1.0;
    }
    float fragDepth = ndc.z * 0.5 + 0.5;
    vec4 rect = spotAtlasRect[slot];
    vec2 atlasUv = rect.xy + uv * rect.zw;
    vec2 texel = spotShadowTexelSize;
    vec2 uvMin = rect.xy + texel;
    vec2 uvMax = rect.xy + rect.zw - texel;
    float bias = 0.00045 + 0.00095 * slope;
    vec2 off = texel * 0.75;
    float vis = 0.0;
    vis += (fragDepth - bias <= texture(spotShadowAtlas, clamp(atlasUv + vec2(-off.x, -off.y), uvMin, uvMax)).r) ? 1.0 : 0.0;
    vis += (fragDepth - bias <= texture(spotShadowAtlas, clamp(atlasUv + vec2( off.x, -off.y), uvMin, uvMax)).r) ? 1.0 : 0.0;
    vis += (fragDepth - bias <= texture(spotShadowAtlas, clamp(atlasUv + vec2(-off.x,  off.y), uvMin, uvMax)).r) ? 1.0 : 0.0;
    vis += (fragDepth - bias <= texture(spotShadowAtlas, clamp(atlasUv + vec2( off.x,  off.y), uvMin, uvMax)).r) ? 1.0 : 0.0;
    return vis * 0.25;
}

void main() {
    vec4 baseColor = (useVertexColor == 1)
                         ? VertexColor
                         : ((useVertexColor == 2) ? (VertexColor * colDiffuse) : colDiffuse);
    vec3 viewDelta = viewPos - FragPos;
    float fragDist = length(viewDelta);
    float fogFactor = smoothstep(fogStart, fogEnd, fragDist);

    // Body-conforming translucent Fresnel energy shield overlay (useVertexColor == 3):
    // stays cleanly transparent across armor plate interiors while catching a
    // crisp holographic energy rim along grazing silhouette edges.
    if (useVertexColor == 3) {
        vec3 N = normalize(Normal);
        vec3 V = viewDelta / max(fragDist, 0.0001);
        float ndv = clamp(abs(dot(N, V)), 0.0, 1.0);
        float fresnel = pow(1.0 - ndv, 1.75);
        float scan = 0.86 + 0.14 * sin(FragPos.y * 16.0 + FragPos.x * 6.0) *
                                   cos(FragPos.z * 6.0);
        float alpha = colDiffuse.a * (0.14 + 0.86 * fresnel) * scan *
                      (1.0 - fogFactor * 0.45);
        vec3 glowCol = mix(colDiffuse.rgb * 0.82, vec3(0.72, 1.0, 0.94),
                           fresnel * 0.58);
        gl_FragColor = vec4(glowCol, clamp(alpha, 0.0, 0.62));
        return;
    }

    // Fog early-out for non-emissive fragments BEFORE sampling texture0,
    // normalizing normals, tile lookups, or running the PBR light loop.
    bool isEmissive = (useVertexColor == 1) && baseColor.a < 0.001;
    if (!isEmissive && fogFactor >= 0.995) {
        gl_FragColor = vec4(fogColor, 1.0);
        return;
    }

    vec4 texSample = texture(texture0, TexCoord);
    vec3 albedo = baseColor.rgb * texSample.rgb;

    // Batched world cubes reserve alpha=0 for emissive surfaces. Emissive glows
    // fade 4x slower through the fog than lit geometry so building fixtures,
    // billboards, visors and lamp lenses read across the district at night.
    // Armored light-diffuser panels (SurfaceKind::EmissivePanel) encode a diode
    // hot-core mask in texSample.a (< 0.98) so bright emitter cores bloom softly
    // toward warm incandescent highlights while dark metallic louvers/mullions
    // stay crisp and high-contrast at grazing and direct angles.
    if (isEmissive) {
        vec3 emColor = albedo;
        if (texSample.a < 0.98) {
            float hotCore = clamp(texSample.a / 0.933, 0.0, 1.0);
            vec3 N = normalize(Normal);
            vec3 V = viewDelta / max(fragDist, 0.0001);
            float ndv = clamp(abs(dot(N, V)), 0.0, 1.0);
            // Recessed diffuser parallax/glare: hotter when viewed straight-on,
            // slightly deeper saturated hue at steep oblique angles.
            float angleLift = 0.72 + 0.28 * pow(ndv, 0.75);
            vec3 hotTint = mix(emColor, vec3(1.0, 0.96, 0.90), 0.44 * hotCore);
            emColor = mix(emColor * (0.82 + 0.18 * angleLift), hotTint * (0.94 + 0.16 * angleLift), hotCore);
        }
        gl_FragColor = vec4(mix(emColor, fogColor, fogFactor * 0.25), 1.0);
        return;
    }

    // World-space macro variation breakup for nearby static world surfaces
    // (skipped past 120u where fog already softens distant tile contrast).
    if (useVertexColor == 1 && fragDist < 120.0) {
        float macro = 0.92 + 0.05 * sin(FragPos.x * 0.043 + FragPos.z * 0.031)
                           + 0.04 * cos(FragPos.x * 0.017 - FragPos.z * 0.053 + FragPos.y * 0.08);
        albedo *= macro;
    }

    // Screen-space tiled light lookup BEFORE normal-map fetch & PBR setup:
    // completely unlit dark tiles (loopCount == 0) skip normal sampling, F0,
    // GGX constants, and the light loop with identical visual output.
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

    // Near-black night sky fill shared identically by world geometry and robot
    // meshes — actual map lights (streetlights, fixtures, headlights, lasers,
    // explosions) perform all illumination with no self-lit robot ambient/IBL.
    vec3 Lo = ambientColor * ambientIntensity * albedo * (1.0 - metallic);
    if (loopCount == 0) {
        vec3 color = Lo / (Lo + vec3(1.0));
        color = sqrt(max(color, vec3(0.0)));
        gl_FragColor = vec4(mix(color * ao, fogColor, fogFactor), 1.0);
        return;
    }

    vec3 geomN = normalize(Normal);
    vec3 V = viewDelta / max(fragDist, 0.0001);

    // Distance-gated analytic normal perturbation: smooth fade from 36u..64u
    // keeps close/mid walls crisp while saving normal-map fetches at range.
    vec3 N = geomN;
    if (fragDist < 64.0 && useNormalMap != 0) {
        vec3 pN = perturbNormal(geomN, TexCoord);
        float nFade = 1.0 - smoothstep(36.0, 64.0, fragDist);
        N = normalize(mix(geomN, pN, nFade));
    }

    vec3 F0 = mix(vec3(0.04), albedo, metallic);
    // Shiny robot metal (>= 0.70) responds strictly to actual lights in the
    // map (no fake ambient/IBL fill): balanced anodized diffuse weight plus
    // crisp dual-lobe metallic specular and light-driven grazing edge sheen.
    bool isShinyMetal = (metallic >= 0.70);
    float diffuseWeight = isShinyMetal ? 0.28 : (1.0 - metallic);
    vec3 albedoInvPiDiff = albedo * (diffuseWeight * (1.0 / PI));
    vec3 baseDiffuse = (vec3(1.0) - F0) * albedoInvPiDiff;

    // Per-fragment GGX constants (roughness-only & view-only) hoisted out of
    // the light loop so each light skips redundant pow/div chains. Matte
    // surfaces (concrete, brick, asphalt, sidewalk, sand: roughness > 0.78,
    // metallic < 0.05) skip Cook-Torrance specular completely.
    float specMaxDist = isShinyMetal ? 155.0 : 48.0;
    bool allowSpecular = (metallic >= 0.05 || roughness <= 0.78) && fragDist < specMaxDist;
    float effRough = isShinyMetal ? max(roughness * 0.78, 0.10) : roughness;
    float a = effRough * effRough;
    float a2 = a * a;
    float rk = effRough + 1.0;
    float k = (rk * rk) / 8.0;
    float oneMinusK = 1.0 - k;
    float kSpecularRadiusFraction = isShinyMetal ? 0.95 : 0.55;

    float NdotV = clamp(dot(N, V), 0.0, 1.0);
    float gV = NdotV / (NdotV * oneMinusK + k);
    vec3 rimTerm = vec3(0.0);
    if (isShinyMetal && allowSpecular) {
        float edgeRim = pow(max(1.0 - NdotV, 0.0), 3.2);
        rimTerm = mix(F0, vec3(0.90, 0.95, 1.0), 0.45) * (edgeRim * 0.22);
    }

    // 2.5D radial depth slice (20 slices over [0, fogEnd]) packed in the upper
    // 20 bits (bits 12..31) of each tile entry so foreground fragments reject
    // distant lights sharing the same screen tile in 1 integer bitwise AND.
    uint fragSliceBit =
        1u << uint(clamp(int(fragDist * (20.0 / max(fogEnd, 1.0))), 0, 19) + 12);

    for (int iter = 0; iter < loopCount; iter++) {
        int i = iter;
        if (useTile) {
            uint uEntry = uint(tileIndices[tileBase + (iter >> 2)][iter & 3]);
            if ((uEntry & fragSliceBit) == 0u) continue;
            i = int(uEntry & 0xFFFu);
        }
        vec4 posRadius = lights[i].posRadius;
        vec4 spotCosActive = lights[i].spotCosActive;
        vec3 offset = posRadius.xyz - FragPos;
        // Sqrt-free radius gate using precomputed radiusSq (spotCosActive.w).
        float distSq = dot(offset, offset);
        if (distSq >= spotCosActive.w) continue;
        bool isSpot = spotCosActive.y > -1.5;
        // Early back-face reject BEFORE inversesqrt() (both omni lights and
        // back sides of walls facing away from a spotlight).
        float geomSide = dot(geomN, offset);
        if (!isSpot && geomSide <= 0.0 && dot(N, offset) <= 0.0) continue;
        if (isSpot && geomSide <= 0.0) continue;
        float invDist = inversesqrt(max(distSq, 1e-8));
        float dist = distSq * invDist;

        vec3 L = offset * invDist;
        float NdotL = max(dot(N, L), 0.0);
        if (!isSpot && NdotL <= 0.0) continue;

        vec4 spotDirFlicker = lights[i].spotDirFlicker;
        float cone = isSpot ? spotConeFactor(L, spotDirFlicker.xyz,
                                             spotCosActive.x, spotCosActive.y)
                            : 1.0;
        if (cone <= 0.0) continue;

        float flicker = spotDirFlicker.w;
        int shadowSlot = -1;
        if (isSpot && flicker >= 9.5) {
            shadowSlot = int(floor(flicker - 9.5));
            flicker = 1.0;
        }

        float baseAtten = isSpot
            ? spotLightAttenuation(dist, spotCosActive.z)
            : pointLightAttenuation(dist, distSq, spotCosActive.z);
        float attenuation = baseAtten * flicker * cone;
        if (attenuation <= 0.0) continue;

        if (useSpotShadows != 0 && shadowSlot >= 0 && shadowSlot < MAX_SPOT_SHADOWS) {
            float shadowVis = sampleSpotShadow(shadowSlot, FragPos, geomN, L);
            if (shadowVis <= 0.001) continue;
            attenuation *= shadowVis;
        }

        vec4 colorIntensity = lights[i].colorIntensity;
        vec3 radiance = colorIntensity.rgb * colorIntensity.a * attenuation;

        // Grazing-angle torch scatter: when a long spotlight skims a flat
        // street from mech height, real rough surfaces catch forward-scattered
        // light along the beam, producing an elongated elliptical pool instead
        // of dying rapidly from steep grazing NdotL.
        float effectiveNdotL = isSpot
            ? mix(NdotL, max(NdotL, 0.28), 0.55 * cone)
            : NdotL;

        if (allowSpecular && dist < posRadius.w * kSpecularRadiusFraction) {
            vec3 H = normalize(V + L);
            float NdotH = max(dot(N, H), 0.0);
            float VdotH = max(dot(V, H), 0.0);

            float D = DistributionGGX(NdotH, a2);
            float gL = NdotL / (NdotL * oneMinusK + k);
            float G = gV * gL;
            vec3 F = fresnelSchlick(VdotH, F0);

            float invDenom = 1.0 / (4.0 * NdotV * NdotL + 0.001);
            vec3 specular = (D * G * invDenom) * F;
            if (isShinyMetal) {
                // Dual-lobe polished+brushed metallic highlight plus hoisted
                // light-driven grazing edge sheen.
                float D_broad = DistributionGGX(NdotH, 0.16);
                vec3 broadSpec = (D_broad * G * invDenom) * F;
                specular = specular * 1.55 + broadSpec * 0.52 + rimTerm;
            }
            Lo += ((vec3(1.0) - F) * albedoInvPiDiff) * radiance * effectiveNdotL +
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
