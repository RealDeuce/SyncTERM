// Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
// Linked after console_gl.frag. Style IDs follow enum st_console_monitor.
const int c1702 = 1, c1084 = 2, cga = 3, ega = 4, vga = 5, mda = 6;
const int amber = 7, television = 8, sc1224 = 9, sm124 = 10, laptop = 11;

float box(vec2 p, vec2 halfSize, float radius)
{
	vec2 d = abs(p) - halfSize + radius;
	return min(max(d.x, d.y), 0.0) + length(max(d, 0.0)) - radius;
}

// Spatial noise only. Keep the grain fixed to the object when resizing.
float hash(vec2 cell)
{
	vec3 h = fract(cell.xyx * vec3(0.1031, 0.1030, 0.0973));
	h += dot(h, h.yzx + 33.33);
	return fract((h.x + h.y) * h.z);
}

float mottling(vec2 p)
{
	vec2 f = fract(p);
	f = f * f * (3.0 - 2.0 * f);
	vec2 i = floor(p);
	return mix(mix(hash(i), hash(i + vec2(1, 0)), f.x),
	           mix(hash(i + vec2(0, 1)), hash(i + 1.0), f.x), f.y) - 0.5;
}

float bell(float x)
{
	return exp(-x * x);
}

// A cut through growth rings, with ripples and long, fine pores along the grain.
vec3 walnut(vec2 p, float aa)
{
	float cut = p.x + 0.05 * mottling(p * vec2(4, 2)) + 0.003 * mottling(p * vec2(33, 6));
	float ring = 89.0 * cut + 2.8 * mottling(vec2(12.0 * cut, p.y * 2.5));
	float bands = mottling(vec2(ring, 0.0)) + 0.58 * mottling(vec2(2.8 * ring, 2.0 * p.y));
	float pores = mottling(vec2(545.0 * cut, 27.0 * p.y));
	float tone = 0.51 + 0.42 * bands + 0.34 * mottling(vec2(26.0 * cut, p.y * 3.0));
	tone += 0.27 * pores * (1.0 - smoothstep(0.001, 0.003, aa));
	return mix(vec3(0.231, 0.115, 0.067), vec3(0.575, 0.34, 0.195), tone);
}

vec3 room(vec2 p, vec2 shell, float radius, float aa)
{
	// The desk recedes towards the back wall. Cast a wider, softer shadow
	// on that wall than immediately under the case.
	float height = p.y - shell.y;
	float side = abs(p.x) - shell.x;
	if (height > -0.12) {
		vec2 top = vec2(3.5 * height, p.x / (1.0 + 0.86 * height));
		vec3 desk = walnut(top + 17.0, 2.0 * aa) * vec3(1.23, 1.32, 1.46);
		float contact = smoothstep(-0.04, 0.09, side - 0.018 * p.x);
		float light = smoothstep(-0.17, 0.20, side - 0.14 * p.x);
		float front = smoothstep(-0.004, 0.065, height);
		desk *= mix((0.25 + 0.75 * contact) * (0.37 + 0.63 * light), 0.95, front);
		desk *= 0.33 + 0.67 * smoothstep(-0.12, -0.087, height);
		// The underside and two rubber feet sit just above the contact shadow.
		float foot = box(vec2(side + 0.103, height), vec2(0.056, 0.012), 0.004);
		if (bezel == laptop)
			foot = box(vec2(p.x, height), vec2(shell.x - 0.016, 0.014), 0.007);
		desk *= 0.34 + 0.66 * smoothstep(0.0, 0.016, foot);
		vec3 rubber = vec3(0.075 + 0.06 * bell((height - 0.006) * 400.0));
		return mix(rubber, desk, smoothstep(-aa, aa, foot));
	}
	float x = p.x + 0.083;
	float board = floor(x / 0.21);
	float seam = x - (board + 0.5) * 0.21;
	float joint = 0.105 - abs(seam);
	float seed = hash(vec2(board, 5.0));
	vec3 wall = walnut(vec2(seam + 6.0 * seed, p.y + seed), aa);
	wall *= 0.82 + 0.29 * seed;
	wall *= 0.18 + 0.82 * smoothstep(0.0009 - aa, 0.003 + aa, joint);
	wall += vec3(0.11, 0.077, 0.048) * sign(seam) * bell((joint - 0.0045) / (0.001 + aa));
	float shadow = box(p - vec2(0.090, 0.065), shell, radius);
	float light = 0.44 + 0.56 * smoothstep(-0.12, 0.235, shadow);
	light *= 0.94 - 0.36 * smoothstep(-0.46, 0.55, p.y + 0.20 * p.x);
	return wall * light + vec3(0.023, 0.019, 0.018);
}

// Cross-section of a rounded extrusion. The front receives soft window
// light from the upper left and warm bounce from the desk below.
vec2 edgeNormal(vec2 p, vec2 halfSize, float radius)
{
	vec2 v = p - clamp(p, -halfSize + radius, halfSize - radius);
	return v / max(0.00001, length(v));
}

vec3 moulding(vec3 plastic, vec2 direction, float slope)
{
	vec3 n = normalize(vec3(direction * slope, 1.0 - slope));
	float diffuse = dot(n, vec3(-0.47, -0.64, 0.60));
	float window = dot(n, vec3(-0.28, -0.37, 0.886));
	vec3 light = vec3(0.52 + 0.71 * diffuse) + vec3(0.27, 0.18, 0.105) * max(0.0, n.y);
	light = max(light, vec3(0.245, 0.208, 0.176));
	vec3 highlight = vec3(0.142, 0.157, 0.18) * pow(max(window, 0.0), 29.0);
	return plastic * light + highlight + 0.078 * pow(slope, 6.0);
}

// Raised mouldings and recessed seams, lit from the upper left.
vec3 panel(vec3 base, vec2 p, vec2 halfSize, float radius, vec3 plastic, float aa)
{
	float d = box(p, halfSize, radius);
	if (d > 0.010) return base;
	vec2 normal = edgeNormal(p, halfSize, max(radius, 0.004));
	float slope = smoothstep(-0.004, 0.001, d);
	vec3 face = moulding(plastic, normal, slope);
	float shadow = box(p - vec2(0.001, 0.002), halfSize, radius);
	base *= 0.27 + 0.73 * smoothstep(-0.002, 0.006, shadow);
	base *= 0.4 + 0.6 * smoothstep(0.0, 0.0025, d);
	return mix(face, base, smoothstep(-aa, aa, d));
}

vec3 dial(vec3 base, vec2 p, float radius, float aa)
{
	vec2 v = p / radius;
	float r = length(v);
	float light = dot(v, vec2(-0.5, -0.8));
	float grooves = cos(32.0 * atan(v.y, v.x + 0.00001));
	base *= 0.28 + 0.72 * smoothstep(0.94, 1.40, length(v - vec2(0.08, 0.16)));
	vec3 metal = vec3(0.42 + 0.28 * light + 0.11 * grooves);
	vec3 cap = vec3(0.21 + 0.13 * light + 0.22 * bell((r - 0.61) * 28.0));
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
	float radius = bezel == vga ? 0.054 : tv ? 0.032 : bezel == laptop ? 0.020 : 0.017;
	vec2 shell = halfSize + vec2(tv ? 0.089 : 0.072, 0.079);
	vec2 q = p - vec2(0.0, 0.021);
	float outside = box(q, shell, radius);
	vec3 wall = vec3(0.0);
	if (outside > -aa)
		wall = room(q, shell, radius, aa);
	if (outside > aa) return wall + 0.023 * grain;

	vec3 plastic = vec3(0.805, 0.775, 0.694);
	if (bezel == c1702) plastic = vec3(0.455, 0.383, 0.30);
	if (bezel == cga) plastic = vec3(0.73, 0.69, 0.605);
	if (bezel == vga) plastic = vec3(0.84, 0.838, 0.799);
	if (st) plastic = vec3(0.72, 0.727, 0.708);
	if (bezel == amber) plastic = vec3(0.235, 0.219, 0.20);
	if (tv) plastic = walnut(p + 3.0, aa);
	if (bezel == laptop) plastic = vec3(0.231, 0.23, 0.246);

	// Broad roll at the edge, a narrow assembly joint, then the front fascia.
	float roll = bezel == vga ? 0.027 : bezel == laptop ? 0.010 : 0.016;
	vec2 normal = edgeNormal(q, shell, radius);
	float slope = smoothstep(-roll, 0.002, outside);
	float joint = outside + roll * 0.49;
	float wear = mottling(p * 14.0) + 0.5 * mottling(p * 55.0);
	plastic *= 0.951 - 0.17 * p.x - 0.13 * p.y + 0.055 * wear;
	vec3 body = moulding(plastic, normal, slope);
	body *= 1.0 - 0.62 * bell(joint / (aa + 0.0007));
	body += 0.12 * bell((joint + 0.002) / (aa + 0.00055));
	body = mix(body, wall, smoothstep(-aa, aa, outside));

	if (bezel == laptop) {
		// Recessed matte panel, rubber stops, latches and two barrel hinges.
		vec3 graphite = plastic;
		vec3 lid = body;
		lid = panel(lid, p, halfSize + 0.027, 0.008, graphite * 0.74, aa);
		lid *= 0.35 + 0.65 * smoothstep(0.001, 0.009, max(border.x, border.y));
		vec2 stop = vec2(border.x + 0.025, p.y + halfSize.y + 0.043);
		lid = panel(lid, stop, vec2(0.026, 0.006), 0.004, graphite * 0.4, aa);
		vec2 hinge = vec2(border.x + 0.068, p.y - halfSize.y - 0.08);
		float shine = bell((hinge.y + 0.009) * 130.0);
		lid = panel(lid, hinge, vec2(0.088, 0.022), 0.005, graphite * 0.69 + 0.17 * shine, aa);
		if (abs(hinge.x) < 0.09 && abs(hinge.y) < 0.021 && abs(hinge.x) > 0.081)
			lid *= 0.42;
		vec2 latch = vec2(p.x, p.y + halfSize.y + 0.048);
		lid = panel(lid, latch, vec2(0.045, 0.007), 0.003, graphite * 0.48, aa);
		vec2 screw = vec2(border.x - 0.048, border.y - 0.036);
		float r = length(screw);
		if (r < 0.011) {
			lid *= 0.18 + 0.82 * smoothstep(0.008, 0.011, r);
			if (r < 0.006 && min(abs(screw.x), abs(screw.y)) > 0.0009)
				lid = vec3(0.29 - 22.0 * screw.y);
		}
		vec2 status = vec2(p.x, border.y - 0.071);
		if (p.y > 0.0 && abs(status.x) < 0.063) {
			status.x = mod(status.x + 0.021, 0.042) - 0.021;
			lid = panel(lid, status, vec2(0.013, 0.004), 0.003, graphite * 0.38, aa);
			if (p.x < -0.021)
				lid += vec3(0.57, 0.92, 0.34) * bell(length(status * vec2(110, 330)));
		}
		return lid + grain * 0.024;
	}

	// The escutcheon transitions from a straight outer flange to the
	// curved glass. Shade the recess inwards and retain all corner cells.
	vec2 edge = abs(glass / unit) - halfSize;
	float gap = max(edge.x, edge.y);
	float width = ibm ? 0.044 : bezel == vga ? 0.036 : 0.034;
	float rim = box(p, halfSize + width, 0.022);
	if (rim < 0.006) {
		vec3 trim = ibm || dark ? vec3(0.164, 0.155, 0.14) : plastic * 0.92;
		float depth = clamp(gap / max(0.0001, gap - rim), 0.0, 1.0);
		vec2 inward = -sign(p) * smoothstep(vec2(-0.034), vec2(0.002), edge - gap);
		float incline = 0.68 - 0.28 * depth - 0.38 * smoothstep(0.76, 1.0, depth);
		vec3 recess = moulding(trim, inward, incline);
		recess *= 0.48 + 0.52 * smoothstep(0.0, 0.57, depth);
		// A thin rubber seal with a reflection from the nearest lit pixels.
		vec2 reflected = clamp(0.5 + point / (2.0 * extent), vec2(0.005), vec2(0.995));
		vec3 glow = textureLod(pixels, reflected, 0.0).rgb;
		vec3 seal = vec3(0.037, 0.04, 0.042) + 0.081 * bell((gap - 0.003) / (aa + 0.001));
		recess = mix(seal, recess, smoothstep(0.006 - aa, 0.007 + aa, gap));
		recess += 0.118 * glow * exp(-gap * 71.0);
		body = mix(recess, body, smoothstep(-aa, aa, rim));
		body *= 1.0 - 0.62 * bell(rim / (aa + 0.0008));
		body += 0.108 * bell((rim - 0.0025) / (aa + 0.0009));
	}

	if (tv && border.x > 0.04 && border.x < 0.077 && abs(p.y) < halfSize.y) {
		float slat = abs(fract(p.y * 122.0) - 0.5);
		body *= 0.18 + 0.82 * smoothstep(0.16, 0.29, slat);
	}
	if (border.y > 0.041 && p.y > 0.0) {
		vec2 strip = vec2(p.x, border.y - 0.071);
		vec2 left = strip + vec2(halfSize.x, 0.0);
		vec2 right = strip - vec2(halfSize.x, 0.0);
		if (tv || bezel == c1702) {
			vec3 enamel = vec3(0.135 + 0.045 * bell((strip.y + 0.018) * 80.0));
			body = panel(body, strip, vec2(halfSize.x + 0.036, 0.024), 0.005, enamel, aa);
			if (bezel == c1702) {
				vec2 cover = strip - vec2(0.058, 0.0);
				body = panel(body, cover, vec2(halfSize.x - 0.18, 0.019), 0.003, enamel, aa);
				body *= 1.0 - 0.66 * smoothstep(0.01, 0.018, cover.y) *
				    (1.0 - smoothstep(0.026, 0.029, abs(cover.x)));
			}
		}
		if (bezel == c1084 || st)
			body = panel(body, strip, vec2(halfSize.x * 0.55, 0.022), 0.004, plastic * 0.97, aa);
		if (st || bezel == amber) {
			if (abs(strip.x) < 0.135 && abs(strip.y) < 0.012)
				body *= 0.32 + 0.68 * smoothstep(0.07, 0.27, abs(fract(p.x * 115.0) - 0.5));
		}
		if (bezel == vga && abs(strip.x) < 0.13) {
			// Sunken channel with five keys and printed adjustment symbols.
			vec2 key = vec2(mod(strip.x + 0.026, 0.052) - 0.026, strip.y + 0.001);
			float channel = box(strip, vec2(0.126, 0.014), 0.012);
			body *= 0.54 + 0.46 * smoothstep(-0.002, 0.003, channel);
			body = panel(body, key, vec2(0.019, 0.011), 0.007, plastic, aa);
			float mark;
			if (abs(strip.x) < 0.026)
				mark = abs(length(key) - 0.005);
			else if (abs(strip.x) < 0.078)
				mark = abs(key.x * sign(strip.x) + abs(key.y) - 0.003);
			else
				mark = strip.x < 0.0 ? abs(key.y) : min(abs(key.x), abs(key.y));
			if (length(key) < 0.0065)
				body *= 0.36 + 0.64 * smoothstep(0.0007 - aa, 0.0007 + aa, mark);
		}
		if (ibm || tv) {
			body = dial(body, right + vec2(0.135, 0), 0.019, aa);
			body = dial(body, right + vec2(0.085, 0), 0.019, aa);
		}
		else {
			vec2 button = right + vec2(0.025, 0.0);
			body = panel(body, button, vec2(0.022, 0.014), 0.006,
			    dark ? vec3(0.30) : plastic * 0.95, aa);
			float symbol = abs(length(button) - 0.0065);
			if (button.y < -0.002 && abs(button.x) < 0.0035) symbol = 0.01;
			if (button.y < 0.0 && button.y > -0.009) symbol = min(symbol, abs(button.x));
			body *= 0.32 + 0.68 * smoothstep(0.0008 - aa, 0.0008 + aa, symbol);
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
	return body + grain * 0.047;
}
