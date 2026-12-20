// Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
// Linked after console_gl.frag. Style IDs follow enum st_console_monitor.
const int c1702 = 1, c1084 = 2, cga = 3, ega = 4, vga = 5, mda = 6;
const int amber = 7, television = 8, sc1224 = 9, sm124 = 10, laptop = 11;

float box(vec2 p, vec2 halfSize, float radius)
{
	vec2 d = abs(p) - halfSize + radius;
	return min(max(d.x, d.y), 0.0) + length(max(d, 0.0)) - radius;
}

// Raised mouldings and recessed seams, lit from the upper left.
vec3 panel(vec3 base, vec2 p, vec2 halfSize, float radius, vec3 plastic, float aa)
{
	float d = box(p, halfSize, radius);
	vec2 edge = p - clamp(p, -halfSize + radius, halfSize - radius);
	float light = dot(edge, vec2(-0.65, -1.0)) / max(0.001, length(edge));
	float rim = smoothstep(-0.0035, 0.0, d);
	vec3 face = plastic + 0.19 * light * rim - 0.06 * p.y;
	return mix(face, base * (0.6 + 0.4 * smoothstep(0.0, 0.003, d)), smoothstep(-aa, aa, d));
}

vec3 dial(vec3 base, vec2 p, float radius, float aa)
{
	vec2 v = p / radius;
	float r = length(v);
	float light = dot(v, vec2(-0.5, -0.8));
	float grooves = cos(32.0 * atan(v.y, v.x + 0.00001));
	vec3 metal = vec3(0.37 + 0.18 * light + 0.05 * grooves);
	vec3 cap = vec3(0.23 + 0.06 * light);
	if (abs(v.x + 0.3 * v.y) < 0.06 && v.y < -0.26) cap = vec3(0.82);
	vec3 knob = mix(cap, metal, smoothstep(0.64, 0.78, r));
	knob *= 1.0 - 0.85 * smoothstep(0.84, 1.0, r);
	return mix(knob, base, smoothstep(radius - aa, radius + aa, length(p)));
}

// Compact, engraved 3 by 5 model numbers on the identification plate.
float digits(vec2 p, int number)
{
	const int glyph[10] = int[10](31599, 11415, 29671, 29647, 23497, 31183, 31215, 29257, 31727, 31695);
	ivec2 cell = ivec2(floor(p / 0.003));
	if (cell.x < 0 || cell.x >= 15 || cell.y < 0 || cell.y >= 5 || cell.x % 4 == 3)
		return 0.0;
	int divisor = cell.x < 4 ? 1000 : cell.x < 8 ? 100 : cell.x < 12 ? 10 : 1;
	int bits = glyph[(number / divisor) % 10];
	return float((bits >> (14 - 3 * cell.y - cell.x % 4)) & 1);
}

vec3 cabinet(vec2 point, vec2 glass, vec2 extent)
{
	// Physical details scale uniformly even for non-4:3 terminals.
	float unit = 2.0 * min(extent.x, extent.y);
	float aa = 0.65 / unit;
	vec2 p = point / unit, halfSize = extent / unit;
	vec2 border = abs(p) - halfSize;
	float grain = fract(52.982 * fract(dot(gl_FragCoord.xy, vec2(0.06711, 0.005837)))) - 0.5;
	bool ibm = bezel == cga || bezel == ega || bezel == mda;
	bool st = bezel == sc1224 || bezel == sm124;
	bool tv = bezel == television;
	bool dark = bezel == amber || tv || bezel == c1702;
	float radius = bezel == vga ? 0.040 : tv ? 0.032 : 0.012;
	vec2 shell = halfSize + vec2(tv ? 0.089 : 0.072, 0.083);
	vec2 q = p - vec2(0.0, 0.021);
	float outside = box(q, shell, radius);
	vec3 wall = vec3(0.115, 0.128, 0.153) * (0.95 - 0.48 * smoothstep(-0.6, 0.6, p.y));
	wall *= 0.24 + 0.76 * smoothstep(0.0, 0.19, outside - p.y * 0.055);
	if (outside > aa) return wall + 0.012 * grain;

	if (bezel == laptop) {
		// Recessed matte panel, rubber stops, latches and two barrel hinges.
		vec3 graphite = vec3(0.255, 0.263, 0.28);
		vec3 lid = panel(wall, q, shell, 0.024, graphite, aa);
		lid = panel(lid, p, halfSize + 0.027, 0.008, graphite * 0.74, aa);
		lid *= 0.35 + 0.65 * smoothstep(0.001, 0.009, max(border.x, border.y));
		vec2 stop = vec2(border.x + 0.025, p.y + halfSize.y + 0.043);
		lid = panel(lid, stop, vec2(0.026, 0.006), 0.004, graphite * 0.4, aa);
		vec2 hinge = vec2(border.x + 0.068, p.y - halfSize.y - 0.08);
		float shine = exp(-pow(abs(hinge.y + 0.009) * 130.0, 2.0));
		lid = panel(lid, hinge, vec2(0.088, 0.022), 0.005, graphite * 0.69 + 0.17 * shine, aa);
		if (abs(hinge.x) < 0.09 && abs(hinge.y) < 0.021 && abs(hinge.x) > 0.081)
			lid *= 0.42;
		vec2 latch = vec2(p.x, p.y + halfSize.y + 0.048);
		lid = panel(lid, latch, vec2(0.045, 0.007), 0.003, graphite * 0.48, aa);
		if (abs(p.y - halfSize.y - 0.062) < 0.003 && abs(p.x) < 0.032)
			lid = abs(p.x) < 0.007 ? vec3(0.57, 0.92, 0.34) : graphite * 0.42;
		return lid + grain * 0.024;
	}

	vec3 plastic = vec3(0.78, 0.754, 0.68);
	if (bezel == c1702) plastic = vec3(0.47, 0.405, 0.33);
	if (bezel == cga) plastic = vec3(0.73, 0.69, 0.605);
	if (bezel == vga) plastic = vec3(0.827, 0.828, 0.8);
	if (st) plastic = vec3(0.71, 0.72, 0.71);
	if (bezel == amber) plastic = vec3(0.235, 0.219, 0.20);
	if (tv) {
		float wood = sin(620.0 * p.x + 3.0 * sin(12.0 * p.y + 54.0 * p.x));
		plastic = vec3(0.40, 0.245, 0.14) * (1.0 + 0.095 * wood + 0.1 * grain);
	}
	plastic *= 1.0 - 0.12 * p.x - 0.075 * p.y - 0.15 * smoothstep(-0.014, 0.0, outside);
	vec3 body = panel(wall, q, shell, radius, plastic, aa);

	// The inside lip follows the glass. A dark gasket separates it from
	// the image so even the terminal's corner cells remain visible.
	vec2 edge = abs(glass / unit) - halfSize;
	float gap = max(edge.x, edge.y);
	vec2 normal = sign(p) * smoothstep(vec2(-0.03), vec2(0.012), edge);
	float light = dot(normal, vec2(0.43, 0.76));
	vec3 trim = ibm || dark ? vec3(0.18, 0.17, 0.155) : plastic * 0.84;
	float rim = box(p, halfSize + (ibm ? 0.046 : 0.035), 0.022);
	if (rim < aa) {
		vec3 recess = trim * (0.68 + 0.27 * light + 0.20 * smoothstep(0.0, 0.025, gap));
		recess += 0.08 * light * smoothstep(-0.005, 0.0, rim);
		vec2 reflected = clamp(0.5 + point / (2.0 * extent), vec2(0.005), vec2(0.995));
		recess += 0.10 * textureLod(pixels, reflected, 0.0).rgb * exp(-gap * 65.0);
		recess *= 0.28 + 0.72 * smoothstep(0.004, 0.012, gap);
		body = mix(recess, body, smoothstep(-aa, aa, rim));
	}

	if (tv && border.x > 0.04 && border.x < 0.077 && abs(p.y) < halfSize.y) {
		float slat = abs(fract(p.y * 122.0) - 0.5);
		body *= 0.18 + 0.82 * smoothstep(0.16, 0.29, slat);
	}
	if (border.y > 0.041 && p.y > 0.0) {
		vec2 strip = vec2(p.x, border.y - 0.071);
		vec2 left = strip + vec2(halfSize.x, 0.0);
		vec2 right = strip - vec2(halfSize.x, 0.0);
		if (tv || bezel == c1702)
			body = panel(body, strip, vec2(halfSize.x + 0.036, 0.024), 0.005, vec3(0.15), aa);
		if (bezel == c1084 || st)
			body = panel(body, strip, vec2(halfSize.x * 0.55, 0.022), 0.004, plastic * 0.97, aa);
		if (st || bezel == amber) {
			if (abs(strip.x) < 0.135 && abs(strip.y) < 0.012)
				body *= 0.32 + 0.68 * smoothstep(0.07, 0.27, abs(fract(p.x * 115.0) - 0.5));
		}
		if (bezel == vga) {
			vec2 key = vec2(mod(strip.x + 0.026, 0.052) - 0.026, strip.y);
			if (abs(strip.x) < 0.13)
				body = panel(body, key, vec2(0.017, 0.009), 0.007, plastic * 0.91, aa);
		}
		if (ibm || tv) {
			body = dial(body, right + vec2(0.135, 0), 0.019, aa);
			body = dial(body, right + vec2(0.085, 0), 0.019, aa);
		}
		else {
			body = panel(body, right + vec2(0.025, 0.0), vec2(0.022, 0.014), 0.006,
			    dark ? vec3(0.30) : plastic * 0.89, aa);
		}
		int model = bezel == c1702 ? 1702 : bezel == c1084 ? 1084 : bezel == cga ? 5153 :
		    bezel == ega ? 5154 : bezel == mda ? 5151 : bezel == sc1224 ? 1224 : bezel == sm124 ? 124 : 0;
		if (model != 0) {
			body = panel(body, left - vec2(0.046, 0.0), vec2(0.056, 0.014), 0.003, vec3(0.145), aa);
			body += 0.73 * digits(left - vec2(0.047, -0.0075), model);
		}
		if (left.x > 0.0 && left.x < 0.035 && abs(left.y) < 0.0075) {
			if (ibm || st)
				body = mod(left.y + 0.009, 0.005) < 0.0025 ? vec3(0.78) : vec3(0.13);
			else if (!tv && bezel != amber)
				body = left.y < -0.0025 ? vec3(0.89, 0.26, 0.19) :
				    left.y < 0.0025 ? vec3(0.97, 0.73, 0.22) : vec3(0.18, 0.56, 0.81);
		}
		float lamp = length(right + vec2(ibm || tv ? 0.018 : 0.068, 0.0));
		vec3 led = bezel == amber ? vec3(1.0, 0.59, 0.08) :
		    bezel == c1702 || bezel == c1084 || tv ? vec3(1.0, 0.17, 0.08) : vec3(0.27, 1.0, 0.41);
		body = mix(vec3(0.084), body, smoothstep(0.007 - aa, 0.007 + aa, lamp));
		body += led * (1.0 - smoothstep(0.003 - aa, 0.005 + aa, lamp) + 0.3 * exp(-lamp * 135.0));
	}
	return body + grain * 0.032;
}
