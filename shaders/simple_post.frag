#version 330 core

uniform sampler2D u_scene;
uniform vec2 u_resolution;
uniform float u_time;
uniform float u_crt_amount;
uniform float u_glitch_amount;
uniform float u_pulse_amount;

in vec2 uv;
out vec4 frag_color;

float hash12(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

vec3 bright_pass(vec3 c) {
    float luma = dot(c, vec3(0.2126, 0.7152, 0.0722));
    return c * smoothstep(0.16, 0.55, luma);
}

void main() {
    vec2 sample_uv = uv;

    // 1. Subtle Glitch: horizontal slice jitter + chromatic aberration on bursts
    if (u_glitch_amount > 0.001) {
        float slice_id = floor(sample_uv.y * 36.0);
        float t_bucket = floor(u_time * 24.0);
        float r = hash12(vec2(slice_id, t_bucket));
        if (r > 0.86) {
            float offset = (hash12(vec2(slice_id + 13.7, t_bucket)) - 0.5) * 0.022 * u_glitch_amount;
            sample_uv.x = clamp(sample_uv.x + offset, 0.0, 1.0);
        }
    }

    vec3 color;
    if (u_glitch_amount > 0.001) {
        float chroma = 0.0045 * u_glitch_amount;
        float r = texture(u_scene, clamp(sample_uv + vec2(chroma, 0.0), 0.0, 1.0)).r;
        float g = texture(u_scene, sample_uv).g;
        float b = texture(u_scene, clamp(sample_uv - vec2(chroma, 0.0), 0.0, 1.0)).b;
        color = vec3(r, g, b);
    } else {
        color = texture(u_scene, sample_uv).rgb;
    }

    // 2. Phosphor Glow + CRT Scanlines + Vignette
    if (u_crt_amount > 0.001) {
        vec2 texel = 1.0 / max(u_resolution, vec2(1.0));
        vec3 glow = vec3(0.0);
        // 8-tap radial bloom around bright glyphs only
        float r1 = 2.0;
        float r2 = 4.5;
        glow += bright_pass(texture(u_scene, sample_uv + vec2( r1,  0.0) * texel).rgb);
        glow += bright_pass(texture(u_scene, sample_uv + vec2(-r1,  0.0) * texel).rgb);
        glow += bright_pass(texture(u_scene, sample_uv + vec2( 0.0,  r1) * texel).rgb);
        glow += bright_pass(texture(u_scene, sample_uv + vec2( 0.0, -r1) * texel).rgb);
        glow += bright_pass(texture(u_scene, sample_uv + vec2( r2,  r2) * texel).rgb) * 0.6;
        glow += bright_pass(texture(u_scene, sample_uv + vec2(-r2,  r2) * texel).rgb) * 0.6;
        glow += bright_pass(texture(u_scene, sample_uv + vec2( r2, -r2) * texel).rgb) * 0.6;
        glow += bright_pass(texture(u_scene, sample_uv + vec2(-r2, -r2) * texel).rgb) * 0.6;
        glow /= 6.4;

        color += glow * (0.42 * min(u_crt_amount, 1.8));

        // Subtle CRT scanlines
        float scan = 0.5 + 0.5 * sin(gl_FragCoord.y * 3.14159265);
        float scan_strength = clamp(0.08 * u_crt_amount, 0.0, 0.18);
        color *= 1.0 - scan_strength * scan;

        // Soft vignette
        vec2 centered = uv - 0.5;
        float dist2 = dot(centered, centered);
        float vig = 1.0 - dist2 * clamp(0.42 * u_crt_amount, 0.0, 0.75);
        color *= clamp(vig, 0.45, 1.0);
    }

    // 3. Subtle WPM edge pulse breath
    if (u_pulse_amount > 0.01) {
        vec2 centered = uv - 0.5;
        float edge = smoothstep(0.28, 0.72, length(centered));
        color += vec3(0.06, 0.05, 0.02) * edge * clamp(u_pulse_amount, 0.0, 1.5);
    }

    frag_color = vec4(color, 1.0);
}
