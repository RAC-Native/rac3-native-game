// Inputs of rac/scene's LIT world vertices, including near clipping.
layout(binding = 8) uniform sampler2DArray tex;
layout(push_constant) uniform Push {
    mat4 clip;
    vec4 fog;
    vec4 fog_colour;
    vec4 bands;
    uint first_layer;
};
layout(location = 0) in vec3 uvl;
layout(location = 1) noperspective in vec4 colour_;
layout(location = 2) noperspective in float clear_;
layout(location = 3) in vec3 from_eye;
layout(location = 0) out vec4 pixel;

vec4 vShW;
int vShKind;

// The device has one comparison sampler, used by the sun. For the lamps do
// the same LEQUAL comparisons and bilinear filtering on a depth gather.
// The signs and axes match lighting_cube_begin's six views.
float cube_visibility(samplerCubeArray depths, vec4 p, float ref) {
    vec3 a = abs(p.xyz);
    vec2 uv;
    if (a.x >= max(a.y, a.z)) uv = vec2(-sign(p.x) * p.z, -p.y) / a.x;
    else if (a.y >= a.z) uv = vec2(p.x, sign(p.y) * p.z) / a.y;
    else uv = vec2(sign(p.z) * p.x, -p.y) / a.z;
    vec2 f = fract((uv * 0.5 + 0.5) * vec2(textureSize(depths, 0).xy) - 0.5);
    vec4 v = step(vec4(ref), textureGather(depths, p));
    return mix(mix(v.w, v.z, f.x), mix(v.x, v.y, f.x), f.y);
}

// RAC3_LIGHTING

void main() {
    uint layer = layers[first_layer + uint(floor(uvl.z + 0.5))];
    uint slot = layer & 255u;
    vShKind = int(layer >> 8);
    vShW = vec4(uShCam + from_eye, 1.0);
    sh_prepare();
    vec4 t = texture(tex, vec3(sh_mat_uv(uvl.xy, slot), uvl.z));
    // The scene vertices include the GS modulation factor. sh_apply takes
    // vertex bytes normalised to 255, before modulation, like Classic.
    vec3 lit = sh_apply(colour_.rgb * (128.0 / 255.0)) * (255.0 / 128.0);
    vec4 c = t * vec4(lit, colour_.a);
    if (slot != 0u) {
        vec3 own = t.rgb * colour_.rgb;
        c.rgb = sh_emissive(c.rgb, own, t.rgb, slot);
        c.rgb = sh_material(c.rgb, own, t.rgb, lit, slot);
        c = sh_glass(c, slot);
    }
#ifdef CUTOUT
    if (c.a < fog_colour.w) discard;
#elif defined(FRINGE)
    if (c.a >= fog_colour.w || c.a <= 0.0) discard;
#endif
    pixel = vec4(mix(fog_colour.rgb, min(c.rgb, 1.0), clear_), min(c.a, 1.0));
#if !defined(CUTOUT) && !defined(FRINGE)
    if (fog_colour.w < 0.0) pixel = vec4(pixel.rgb * (fog_colour.w == -16.0 ? pixel.a : -fog_colour.w), 0.0);
#endif
    if (sh_dbg.x >= 0.0) pixel = sh_dbg;
}
