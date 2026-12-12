#ifndef VISUAL_LAB_DAC_ENCODE_H
#define VISUAL_LAB_DAC_ENCODE_H
/* The final colour encoding for the CRT adapter boards, as GLSL. One source
 * for the program (visual_lab/display.c) and for the on-device proof that it
 * matches what the desktop compositor did (tests/colour_check.c).
 *
 *   reverseBits  each channel's six bits reversed (board with reversed resistors)
 *   repackBits   the 18 bits of RGB666 packed into the low 18 bits of an
 *                RGB888 bus (Pi 5: B0..B5 on bus bits 0-5, G on 6-11, R on 12-17)
 *   packAlpha    colour times its own alpha first: what showing the canvas
 *                over black did before the compositor packed the screen. It is
 *                done the way the GPU's blend unit does it, which is not exact
 *                rounding: measured on the Pi 5 (tests/colour_check.c, every
 *                pair) it is (v*a*257 + 32768) >> 16 for 8-bit v and a, and the
 *                texture unit returns 8-bit texels at 16-bit float precision,
 *                so v and a are first made exact integers. All of it is exact
 *                in 32-bit floats (every value stays below 2^24).
 * Float arithmetic only, so it also compiles as GLSL 1.20. */
#include <stdbool.h>
#include <stdio.h>

/* Versions of the same arithmetic (tests/colour_check.c proves each):
 *   LAB_DAC_FLOAT    the reference, mode chosen by uniforms; GLSL 1.20 or 3.30
 *   LAB_DAC_INTEGER  GLSL 3.30 integers (V3D has no 32-bit integer multiply: slower there)
 *   LAB_DAC_PI5      GLSL 3.30, the Pi 5's mode built in (pack, alpha, no reversal):
 *                    no branches, every product exact in 32-bit floats */
enum { LAB_DAC_FLOAT, LAB_DAC_INTEGER, LAB_DAC_PI5 };
static inline int lab_dac_shader_source_ex(char *out, size_t size, bool gl21, int version);
static inline int lab_dac_shader_source(char *out, size_t size, bool gl21){ return lab_dac_shader_source_ex(out, size, gl21, LAB_DAC_FLOAT); }
static inline int lab_dac_shader_source_ex(char *out, size_t size, bool gl21, int version){
    if(version==LAB_DAC_PI5&&!gl21)
        return snprintf(out, size,
        "#version 330\n"
        "in vec2 fragTexCoord;\n"
        "out vec4 finalColor;\n"
        "uniform sampler2D texture0;\n"
        "uniform float reverseBits;\n"   /* unused: kept so the program sets the same uniforms */
        "uniform float repackBits;\n"
        "uniform float packAlpha;\n"
        "void main(){\n"
        "  vec4 q = floor(clamp(texture(texture0, fragTexCoord), 0.0, 1.0)*255.0 + 0.5);\n"
        "  vec3 n = floor(floor((q.rgb*q.a*257.0 + 32768.0)*(1.0/65536.0))*0.25);\n"
        "  float r4 = floor(n.r*0.0625), g2 = floor(n.g*0.25);\n"
        "  finalColor = vec4(r4, (n.r - r4*16.0)*16.0 + g2, (n.g - g2*4.0)*64.0 + n.b, 255.0)*(1.0/255.0);\n"
        "}\n");
    if(version==LAB_DAC_INTEGER&&!gl21)
        return snprintf(out, size,
        "#version 330\n"
        "in vec2 fragTexCoord;\n"
        "out vec4 finalColor;\n"
        "uniform sampler2D texture0;\n"
        "uniform float reverseBits;\n"
        "uniform float repackBits;\n"
        "uniform float packAlpha;\n"
        "uint reverse6(uint n){\n"
        "  return ((n&1u)<<5)|((n&2u)<<3)|((n&4u)<<1)|((n&8u)>>1)|((n&16u)>>3)|((n&32u)>>5);\n"
        "}\n"
        "void main(){\n"
        "  vec4 c = texture(texture0, fragTexCoord);\n"
        "  uvec4 q = uvec4(clamp(c, 0.0, 1.0)*255.0 + 0.5);\n"
        "  uvec3 v = q.rgb;\n"
        "  if (packAlpha > 0.5) v = (v*q.a*257u + 32768u) >> 16;\n"
        "  uvec3 n = v >> 2;\n"
        "  if (reverseBits > 0.5) n = uvec3(reverse6(n.r), reverse6(n.g), reverse6(n.b));\n"
        "  if (repackBits > 0.5){\n"
        "    uint w = (n.r << 12) | (n.g << 6) | n.b;\n"
        "    finalColor = vec4(vec3(uvec3(w >> 16, (w >> 8) & 255u, w & 255u))/255.0, 1.0);\n"
        "  } else finalColor = vec4(vec3(n << 2)/255.0, c.a);\n"
        "}\n");
    return snprintf(out, size,
        "%s\n%s vec2 fragTexCoord;\n%s\n"
        "uniform sampler2D texture0;\n"
        "uniform float reverseBits;\n"
        "uniform float repackBits;\n"
        "uniform float packAlpha;\n"
        "float reverse6(float n){\n"
        "  float r = mod(n, 2.0)*32.0;\n"
        "  r += mod(floor(n/2.0), 2.0)*16.0;\n"
        "  r += mod(floor(n/4.0), 2.0)*8.0;\n"
        "  r += mod(floor(n/8.0), 2.0)*4.0;\n"
        "  r += mod(floor(n/16.0), 2.0)*2.0;\n"
        "  return r + mod(floor(n/32.0), 2.0);\n"
        "}\n"
        "void main(){\n"
        "  vec4 c = %s(texture0, fragTexCoord);\n"
        "  if (packAlpha > 0.5){\n"
        "    vec4 q = floor(clamp(c, 0.0, 1.0)*255.0 + 0.5);\n"
        "    c.rgb = floor((q.rgb*q.a*257.0 + 32768.0)/65536.0)/255.0;\n"
        "  }\n"
        "  vec3 n = floor(floor(clamp(c.rgb, 0.0, 1.0)*255.0 + 0.5)/4.0);\n"
        "  vec3 r = n;\n"
        "  if (reverseBits > 0.5) r = vec3(reverse6(n.r), reverse6(n.g), reverse6(n.b));\n"
        "  vec3 encoded = r*4.0;\n"
        "  if (repackBits > 0.5){\n"
        "    encoded = vec3(floor(r.r/16.0), mod(r.r,16.0)*16.0 + floor(r.g/4.0), mod(r.g,4.0)*64.0 + r.b);\n"
        "  }\n"
        "  %s = vec4(encoded/255.0, repackBits > 0.5 ? 1.0 : c.a);\n"
        "}\n",
        gl21?"#version 120":"#version 330",gl21?"varying":"in",gl21?"":"out vec4 finalColor;",
        gl21?"texture2D":"texture",gl21?"gl_FragColor":"finalColor");
}

/* The same packing on the CPU: one 8-bit RGB colour to the three bytes the
 * Pi 5's RGB888 bus carries. */
static inline void lab_dac_pack_rgb888(const unsigned char in[3], unsigned char out[3]){
    unsigned r = in[0] >> 2, g = in[1] >> 2, b = in[2] >> 2, word = (r << 12) | (g << 6) | b;
    out[0] = (unsigned char)(word >> 16); out[1] = (unsigned char)(word >> 8); out[2] = (unsigned char)word;
}
/* The whole shader on the CPU for an opaque colour (any of the modes). */
static inline void lab_dac_encode_rgb(const unsigned char in[3], unsigned char out[3], bool reverse, bool repack){
    unsigned char n[3];
    for(int c = 0; c < 3; c++){
        unsigned v = in[c] >> 2, r = 0;
        if(reverse){ for(int b = 0; b < 6; b++) if(v & (1u << b)) r |= 1u << (5 - b); v = r; }
        n[c] = (unsigned char)(v << 2);
    }
    if(repack) lab_dac_pack_rgb888(n, out); else { out[0] = n[0]; out[1] = n[1]; out[2] = n[2]; }
}
#endif
