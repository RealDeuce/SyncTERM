// Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
// Linked after console_gl.frag. Style IDs follow enum st_console_monitor.
uniform int opening;
uniform ivec2 inset;
const int c1702 = 1, c1084 = 2, cga = 3, ega = 4, vga = 5, mda = 6;
const int amber = 7, television = 8, sc1224 = 9, sm124 = 10, laptop = 11, apple = 12;

float box(vec2 p, vec2 halfSize, float radius)
{
	vec2 d = abs(p) - halfSize + radius;
	vec2 corner = max(d, 0.0);
	float arc = length(corner);
	// Apple cases ease away from the straight sides more gradually than
	// a circular fillet. Blend circular and fourth-power profiles.
	if (bezel == apple)
		arc = mix(arc, sqrt(length(corner * corner)), 0.60);
	return min(max(d.x, d.y), 0.0) + arc - radius;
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

// Small pad-printed captions. Each glyph packs five rows of three dots.
const int alphabet[26] = int[26](11245,27566,14627,27502,
    31143,31140,14699,23533,29847,
    4714,23469,18727,24557,24573,
    11114,27556,11131,27565,14478,
    29842,23407,23402,23549,23213,
    23186,29351);

float caption(vec2 p, float size, int word)
{
	// ATARI, VIEWSONIC, VIDEO, AUDIO, MONITOR, MODEL, SC, SM, IBM
	const int letters[43] = int[43](0,19,0,17,8, 21,8,4,22,18,14,13,8,2, 21,8,3,4,14, 0,20,3,8,14,
	    12,14,13,8,19,14,17, 12,14,3,4,11, 18,2, 18,12, 8,1,12);
	const int start[10] = int[10](0,5,14,19,24,31,36,38,40,43);
	ivec2 cell = ivec2(floor(p / size));
	if (cell.x < 0 || cell.x >= (start[word+1] - start[word])*4 || cell.y < 0 ||
	    cell.y >= 5 || cell.x % 4 == 3)
		return 0.0;
	int bits = alphabet[letters[start[word] + cell.x / 4]];
	return float((bits >> (14 - 3 * cell.y - cell.x % 4)) & 1);
}

// Rounded lower case lettering and the split C on the metal badge.
float commodore(vec2 p, float aa)
{
	if (abs(p.y) > 0.034 || p.x < -0.035 || p.x > 0.27) return 0.0;
	if (p.x < 0.030) {
		float d = max(abs(length(p) - 0.017) - 0.0055, p.x - 0.003);
		vec2 flag = vec2(p.x - 0.014, abs(p.y) - 0.006);
		d = min(d, box(flag, vec2(0.009, 0.004), 0.0));
		return 1.0 - smoothstep(-aa, aa, d);
	}
	float index = floor((p.x - 0.030) / 0.026);
	if (index > 8.0) return 0.0;
	vec2 v = p - vec2(0.043 + 0.026 * index, 0.002);
	float d = abs(box(v, vec2(0.0093, 0.0067), 0.0045)) - 0.0023;
	if (index == 0.0 || index == 8.0) {
		if (v.x > 0.0) d = max(d, 0.0033 - abs(v.y));
		if (index == 8.0) d = min(d, box(v, vec2(0.009, 0.0013), 0.0));
	}
	if (index == 2.0 || index == 3.0 || index == 7.0) {
		d = max(d, v.y - 0.003);
		d = min(d, box(vec2(abs(v.x) - 0.0093, v.y), vec2(0.0023, 0.009), 0.0));
		if (index == 7.0 && v.x > 0.0) d = max(d, v.y + 0.004);
		if (index != 7.0) d = min(d, box(v, vec2(0.002, 0.009), 0.0));
	}
	if (index == 5.0)
		d = min(d, box(v + vec2(-0.0093, 0.006), vec2(0.0023, 0.011), 0.0));
	return 1.0 - smoothstep(-aa, aa, d);
}

vec3 commodore1702(vec3 body, vec3 plastic, vec2 p, vec2 halfSize, vec2 shell, float aa)
{
	// Black picture frame, champagne trim and two stacked lower panels.
	vec2 frame = p + vec2(0.0, 0.034);
	vec2 edge = vec2(shell.x - 0.029, halfSize.y + 0.126);
	float d = box(frame, edge, 0.024);
	if (d < 0.018) {
		body = panel(body, frame, edge + 0.012, 0.025, vec3(0.94, 0.86, 0.71), aa);
		body = panel(body, frame, edge, 0.021, vec3(0.101, 0.095, 0.096), aa);
		float stepIn = d + 0.066;
		body *= 0.53 + 0.47 * smoothstep(-0.022, 0.0, stepIn);
		body += 0.085 * bell(stepIn / (aa + 0.002));
	}
	vec2 strip = vec2(p.x, p.y - halfSize.y - 0.174);
	if (strip.y < -0.06) return body;
	body *= 0.27 + 0.73 * smoothstep(-0.064, -0.028, strip.y);
	body *= 1.0 - 0.88 * bell((strip.y - 0.064) * 145.0);
	vec2 badge = strip + vec2(0.0, 0.006);
	body = panel(body, badge, vec2(0.27, 0.042), 0.004, vec3(0.25, 0.217, 0.18), aa);
	body += 0.61 * commodore(badge + vec2(0.229, 0.002), aa);
	if (badge.x > 0.04 && badge.x < 0.155 && abs(badge.y) < 0.035) {
		const vec3 rainbow[5] = vec3[5](vec3(0.91,0.22,0.08),vec3(1,0.56,0.05),vec3(0.96,0.85,0.17),
		    vec3(0.14,0.66,0.29),vec3(0.18,0.50,0.86));
		float band = (badge.y + 0.035) / 0.014;
		body = rainbow[clamp(int(band), 0, 4)] * (0.45 + 0.55 * smoothstep(0.05, 0.30, fract(band)));
	}
	body = panel(body, badge - vec2(0.201, 0.0), vec2(0.032, 0.036), 0.003, vec3(0.075), aa);
	body += vec3(0.93, 0.12, 0.035) * bell(length(badge - vec2(0.201, 0.0)) * 88.0);
	vec2 label = strip - vec2(shell.x - 0.295, 0.0);
	body = panel(body, label, vec2(0.131, 0.035), 0.002, vec3(0.86, 0.813, 0.73), aa);
	label.x *= 0.7;
	body *= 1.0 - 0.84 * caption(label + vec2(0.077, 0.022), 0.003, 2);
	body *= 1.0 - 0.84 * caption(label + vec2(0.009, 0.022), 0.003, 4);
	body *= 1.0 - 0.84 * caption(label + vec2(0.077, -0.006), 0.003, 5);
	body *= 1.0 - 0.84 * digits(label + vec2(0.009, -0.006), 1702);
	body = panel(body, strip - vec2(shell.x - 0.092, 0.0), vec2(0.043, 0.029), 0.003, plastic * 0.59, aa);

	// Hinged cover and the yellow video and white audio RCA sockets.
	vec2 lower = strip - vec2(0.0, 0.136);
	body = panel(body, lower + vec2(0.150, 0.0), vec2(shell.x - 0.165, 0.063), 0.007, plastic, aa);
	vec2 jack = lower - vec2(shell.x - 0.151, -0.007);
	vec3 ring = jack.x < 0.0 ? vec3(1.0, 0.81, 0.12) : vec3(0.95, 0.93, 0.82);
	body *= 1.0 - 0.75 * caption(jack + vec2(0.076, -0.042), 0.003, 2);
	body *= 1.0 - 0.75 * caption(jack - vec2(0.018, 0.042), 0.003, 3);
	jack.x = abs(jack.x) - 0.047;
	float r = length(jack);
	if (r < 0.038) {
		body = mix(vec3(0.043), ring, smoothstep(0.011, 0.015, r));
		body = mix(body, vec3(0.67 - 8.0 * jack.y), smoothstep(0.020, 0.023, r));
		body *= 1.0 - 0.90 * smoothstep(0.024, 0.031, r);
	}
	return body;
}

// The Monitor IIc and AppleColor RGB share a plain lower lip with an
// inset six-colour badge and a slanted green indicator.
vec3 applePanel(vec3 body, vec2 p, vec2 frame, float aa)
{
	vec2 badge = (p - frame * vec2(-0.32, 0.435)) / 0.039;
	if (abs(badge.x) < 1.0 && abs(badge.y) < 1.2) {
		vec2 lobe = vec2(abs(badge.x) - 0.29 + 0.14 * badge.y, badge.y - 0.13);
		float fruit = length(lobe * vec2(1.9, 1.44)) - 1.0;
		float bite = length(badge - vec2(0.87, -0.15)) - 0.35;
		vec2 leaf = badge - vec2(0.17, -0.82);
		float tip = max(length(leaf - 0.24), length(leaf + 0.24)) - 0.45;
		float d = min(max(fruit, -bite), tip) * 0.039;
		const vec3 stripes[6] = vec3[6](vec3(0.31,0.62,0.19), vec3(1.0,0.76,0.05),
		    vec3(0.97,0.42,0.09), vec3(0.85,0.10,0.12), vec3(0.55,0.16,0.52), vec3(0.04,0.52,0.79));
		vec3 enamel = stripes[clamp(int((badge.y + 0.54) * 4.4), 0, 5)];
		body *= 0.46 + 0.54 * smoothstep(0.0, 0.002 + aa, d);
		body = mix(enamel, body, smoothstep(-aa, aa, d));
	}
	vec2 lamp = p - frame * vec2(0.32, 0.4375);
	lamp.x += 0.37 * lamp.y;
	float slot = box(lamp, vec2(0.005, 0.026), 0.002);
	body = mix(vec3(0.055, 0.14, 0.10), body, smoothstep(-aa, aa, slot));
	body += vec3(0.28, 0.84, 0.19) * (1.0 - smoothstep(-0.003 - aa, -0.001 + aa, slot));
	return body;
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
	float radius = bezel == vga ? 0.029 : ibm || st ? 0.050 : 0.017;
	// Locate the whole face relative to the image. Each model has its
	// own opening in st_gl_layout. Mouldings stay in physical units.
	vec2 frame = 200.0 * halfSize / float(opening);
	vec2 q = p + halfSize + frame * (vec2(inset) * 0.01 - 0.5);
	vec2 shell = frame * vec2(0.48, 0.483);
	// The corner spans roughly 6% of the IIc face height and 3.5%
	// on the AppleColor RGB. Use their midpoint for the shared case.
	if (bezel == apple) radius = 2.0 * shell.y * 0.0475;
	if (bezel == c1702) shell.x = frame.x * 0.435;
	if (bezel == c1084 || st) shell.x = frame.x * 0.456;
	if (ibm) shell.x = frame.x * 0.495;
	if (bezel == vga || bezel == laptop) {
		shell.x = halfSize.x + (bezel == laptop ? 0.096 : 0.072);
		q.y += 0.003;
	}
	float outside = box(q, shell, radius);
	vec3 wall = vec3(0.0);
	if (outside > -aa)
		wall = room(q, shell, radius, aa);
	if (outside > aa) return wall + 0.023 * grain;

	vec3 plastic = vec3(0.805, 0.775, 0.694);
	if (bezel == c1702) plastic = vec3(0.78, 0.712, 0.634);
	if (bezel == apple) plastic = vec3(0.855, 0.842, 0.794);
	if (bezel == cga) plastic = vec3(0.73, 0.69, 0.605);
	if (bezel == vga) plastic = vec3(0.84, 0.838, 0.799);
	if (st) plastic = vec3(0.72, 0.727, 0.708);
	if (bezel == amber) plastic = vec3(0.865, 0.816, 0.715);
	if (tv) {
		// Brushed aluminium fascia with a separate charcoal tuner panel.
		float brush = mottling(vec2(6.0 * p.x, 640.0 * p.y));
		float reflection = bell((p.x + 0.32 + 0.15 * p.y) * 3.6);
		plastic = vec3(0.57, 0.58, 0.59) + 0.095 * brush + 0.19 * reflection;
		if (p.x > halfSize.x + 0.083)
			plastic = vec3(0.19, 0.188, 0.18) + 0.027 * brush;
	}
	if (bezel == laptop) plastic = vec3(0.17, 0.173, 0.201);

	// Broad roll at the edge, a narrow assembly joint, then the front fascia.
	float roll = bezel == vga ? 0.027 : bezel == laptop || bezel == apple ? 0.010 : 0.016;
	vec2 normal = edgeNormal(q, shell, radius);
	float slope = smoothstep(-roll, 0.002, outside);
	float joint = outside + roll * 0.49;
	float wear = mottling(p * 14.0) + 0.5 * mottling(p * 55.0);
	plastic *= 0.951 - 0.17 * p.x - 0.13 * p.y + 0.055 * wear;
	vec3 body = moulding(plastic, normal, slope);
	if (bezel != apple) {
		body *= 1.0 - 0.62 * bell(joint / (aa + 0.0007));
		body += 0.12 * bell((joint + 0.002) / (aa + 0.00055));
	}
	body = mix(body, wall, smoothstep(-aa, aa, outside));

	if (bezel == laptop) {
		// Recessed matte panel, rubber stops, latches and two barrel hinges.
		vec3 graphite = plastic;
		vec3 lid = body;
		lid = panel(lid, p, halfSize + 0.027, 0.008, graphite * 0.74, aa);
		lid *= 0.35 + 0.65 * smoothstep(0.001, 0.009, max(border.x, border.y));
		vec2 slider = p - vec2(halfSize.x + 0.059, 0.255);
		if (abs(slider.x) < 0.015 && abs(slider.y) < 0.127)
			lid *= 0.24 + 0.14 * sin(550.0 * slider.y);
		lid = panel(lid, slider, vec2(0.017, 0.026), 0.003, graphite * 1.35, aa);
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
	if (bezel == c1702) body = commodore1702(body, plastic, p, halfSize, shell, aa);
	if (ibm) {
		vec2 inner = shell - vec2(0.156, 0.145);
		float well = box(q, inner, 0.064);
		if (well < 0.009) {
			vec2 side = -edgeNormal(q, inner, 0.064);
			vec3 tray = moulding(plastic * 0.80, side, 0.75 * smoothstep(-0.045, 0.0, well));
			tray *= 0.70 + 0.30 * smoothstep(0.0, 0.12, -well);
			float divider = p.x - halfSize.x - 0.106;
			tray *= 1.0 - 0.55 * bell((divider - 0.012) * 62.0);
			tray += 0.12 * bell((divider + 0.007) * 95.0);
			body = mix(tray, body, smoothstep(-aa, aa, well));
			body += 0.085 * bell((well - 0.003) / (aa + 0.0015));
		}
		vec2 controls = p - vec2(1.45 * halfSize.x, 0.0);
		vec2 badge = controls + vec2(0.0, 0.38);
		body = panel(body, badge, vec2(0.063), 0.006, plastic * 0.95, aa);
		body *= 1.0 - 0.77 * caption(badge + vec2(0.044, 0.040), 0.008, 8);
		int model = bezel == mda ? 5151 : bezel == cga ? 5153 : 5154;
		body *= 1.0 - 0.76 * digits(badge - vec2(-0.0225, 0.022), model);
		if (bezel != mda) {
			if (abs(badge.x) < 0.05 && abs(badge.y - 0.05) < 0.007)
				body = badge.x < -0.017 ? vec3(0.9,0.1,0.1) : badge.x < 0.017 ?
				    vec3(0.11,0.81,0.20) : vec3(0.11,0.32,0.8);
			body = dial(body, controls, 0.055, aa);
			if (length(controls + vec2(0.0, 0.107)) < 0.013)
				body = vec3(0.17,0.77,0.20);
			if (bezel == ega && length(controls) < 0.043) body += plastic * 0.64;
		}
		for (int i = 0; i < 2; ++i) {
			vec2 knob = controls - vec2(0.0, 0.168 + 0.172 * float(i));
			body = dial(body, knob, 0.055, aa);
			if (bezel == ega && length(knob) < 0.043) body += plastic * 0.64;
			// Contrast and brightness symbols on the two black caps.
			float r = length(knob);
			if (r < 0.032) {
				float ink = abs(r - 0.016);
				if (i == 0 && knob.x + knob.y < 0.0)
					ink = max(0.0, r - 0.016);
				if (i == 1 && r > 0.022 && r < 0.029)
					ink = min(ink, 0.25 * r * abs(sin(4.0 * atan(knob.y, knob.x))));
				body = mix(vec3(0.83), vec3(0.065), smoothstep(0.001, 0.002 + aa, ink));
			}
		}
	}
	if (bezel == c1084) {
		float seam = box(p, vec2(shell.x - 0.033, halfSize.y + 0.093), 0.012);
		body *= 1.0 - 0.77 * bell(seam / (aa + 0.003));
	}
	if (tv && border.x < 0.083 && border.y < 0.092)
		body = vec3(0.13 + 0.54 * bell((max(border.x, border.y) - 0.071) * 422.0));
	float width = ibm ? 0.085 : bezel == c1702 ? 0.067 : tv ? 0.064 : st ? 0.031 :
	    bezel == vga ? 0.036 : bezel == amber ? 0.033 : bezel == apple ? 0.046 : 0.055;
	float rim = box(p, halfSize + width, bezel == apple ? 0.024 : 0.022);
	if (rim < 0.006) {
		vec3 trim = bezel == c1702 || bezel == amber ? vec3(0.134, 0.128, 0.125) :
		    tv ? vec3(0.32, 0.33, 0.34) : plastic * (ibm ? 0.82 : 0.92);
		float depth = clamp(gap / max(0.0001, gap - rim), 0.0, 1.0);
		vec2 inward = -sign(p) * smoothstep(vec2(-0.034), vec2(0.002), edge - gap);
		float incline = 0.68 - 0.28 * depth - 0.38 * smoothstep(0.76, 1.0, depth);
		if (bezel == apple) {
			// The Apple recess has four flat bevels meeting at mitred corners.
			inward = -sign(p) * smoothstep(vec2(-0.005), vec2(0.0), edge - gap);
			incline = 0.46;
		}
		vec3 recess = moulding(trim, inward, incline);
		recess *= bezel == apple ? 0.78 + 0.22 * depth : 0.48 + 0.52 * smoothstep(0.0, 0.57, depth);
		// A thin rubber seal with a reflection from the nearest lit pixels.
		vec2 reflected = clamp(0.5 + point / (2.0 * extent), vec2(0.005), vec2(0.995));
		vec3 glow = textureLod(pixels, reflected, 0.0).rgb;
		vec3 seal = vec3(0.037, 0.04, 0.042) + 0.081 * bell((gap - 0.003) / (aa + 0.001));
		recess = mix(seal, recess, smoothstep(0.006 - aa, 0.007 + aa, gap));
		recess += 0.118 * glow * exp(-gap * 71.0);
		body = mix(recess, body, smoothstep(-aa, aa, rim));
		if (bezel != apple)
			body *= 1.0 - 0.62 * bell(rim / (aa + 0.0008));
		body += 0.108 * bell((rim - 0.0025) / (aa + 0.0009));
	}

	if (bezel == apple) return applePanel(body, p, frame, aa) + 0.028 * grain;
	if (ibm || bezel == c1702) return body + 0.048 * grain;
	if (tv) {
		vec2 controls = p - vec2(halfSize.x * 1.38, 0.0);
		if (p.x > halfSize.x + 0.083) {
			body *= 0.25 + 0.75 * smoothstep(0.086, 0.106, border.x);
			body += 0.28 * bell((border.x - 0.094) * 340.0);
			// Two stepped channel selectors with a ring of tuning marks.
			vec2 centre = controls + vec2(0.0, 0.144);
			centre.y = abs(centre.y) - 0.15;
			float r = length(centre);
			if (r < 0.14) {
				body = dial(body, centre, 0.132, aa);
				if (r > 0.096 && r < 0.12)
					body += 0.5 * smoothstep(0.84, 1.0, cos(24.0 * atan(centre.y, centre.x)));
				vec2 handle = mat2(0.93, -0.36, 0.36, 0.93) * centre;
				body = panel(body, handle, vec2(0.077, 0.021), 0.01, vec3(0.64), aa);
			}
			vec2 small = vec2(abs(controls.x) - 0.064, controls.y + 0.48);
			body = dial(body, small, 0.036, aa);
			if (abs(controls.x) < 0.113 && abs(controls.y - 0.36) < 0.169) {
				float hole = length(fract(controls * 65.0) - 0.5);
				body *= 0.10 + 0.90 * smoothstep(0.23, 0.40, hole);
			}
		}
		return body + grain * 0.047;
	}
	if (p.y < halfSize.y) {
		// A small multicolour decal at the upper left of the VGA housing.
		vec2 decal = p + vec2(halfSize.x - 0.012, halfSize.y + 0.046);
		if (bezel == vga && abs(decal.x) < 0.027 && abs(decal.y) < 0.010) {
			float x = mod(decal.x + 0.027, 0.018) - 0.009;
			if (length(vec2(x, decal.y * 0.67)) < 0.008)
				body = decal.y < -0.002 ? vec3(0.71, 0.11, 0.05) :
				    decal.y < 0.003 ? vec3(0.92, 0.62, 0.04) : vec3(0.09, 0.31, 0.42);
		}
		return body + grain * 0.047;
	}
	vec2 strip = vec2(p.x, border.y);
	vec3 ink = vec3(0.072, 0.21, 0.35);
	if (bezel == c1084) {
		vec2 door = strip - vec2(0.07, 0.158);
		body = panel(body, door, vec2(shell.x * 0.52, 0.058), 0.006, plastic * 0.98, aa);
		body = mix(body, ink, commodore((door + vec2(0.150, 0.0)) * 0.75, aa * 0.75));
		body = mix(body, ink, digits((strip + vec2(shell.x - 0.080, -0.141)) * 0.43, 1084));
		vec2 power = strip - vec2(shell.x - 0.14, 0.158);
		body = panel(body, power, vec2(0.064, 0.058), 0.004, plastic, aa);
		if (abs(power.x) < 0.028 && abs(power.y + 0.018) < 0.007)
			body = vec3(0.79, 0.08, 0.039);
	}
	else if (st) {
		vec2 plaque = strip + vec2(shell.x - 0.42, -0.107);
		body = panel(body, vec2(plaque.x + plaque.y, plaque.y), vec2(0.288, 0.033), 0.002,
		    plastic * 1.05, aa);
		body = mix(body, ink, caption(plaque + vec2(0.225, 0.020), 0.008, 0));
		float prefix = caption(plaque - vec2(0.044, -0.0175), 0.007, bezel == sc1224 ? 6 : 7);
		vec2 number = plaque - vec2(0.10, -0.0175);
		if (bezel == sm124) number.x += 0.028;
		if (plaque.x >= 0.10)
			prefix = digits(number * (3.0 / 7.0), bezel == sc1224 ? 1224 : 124);
		body = mix(body, vec3(0.31), prefix);
		if (abs(p.x - halfSize.x + 0.022) < 0.015 && abs(strip.y - 0.107) < 0.006)
			body = vec3(0.07, 0.39, 0.20);
	}
	else if (bezel == amber) {
		body *= 1.0 - 0.72 * bell((strip.y - 0.089) * 280.0);
		if (abs(strip.y - 0.111) < 0.013 && abs(border.x + 0.135) < 0.117)
			body *= 0.21 + 0.79 * smoothstep(0.20, 0.37, fract(strip.x * 94.0));
	}
	else if (bezel == vga) {
		body = mix(body, vec3(0.29), caption(strip + vec2(0.065, -0.044), 0.0037, 1));
		vec2 row = strip - vec2(0.165, 0.077);
		if (abs(row.x) < 0.104) {
			vec2 key = vec2(mod(row.x, 0.052) - 0.026, row.y);
			body = panel(body, key, vec2(0.024, 0.011), 0.002, plastic, aa);
			float mark = abs(key.x * sign(row.x) + abs(key.y) - 0.003);
			if (abs(row.x) > 0.052)
				mark = row.x < 0.0 ? abs(key.y) : min(abs(key.x), abs(key.y));
			if (length(key) < 0.0065)
				body *= 0.36 + 0.64 * smoothstep(0.0007 - aa, 0.0007 + aa, mark);
		}
		vec2 button = row - vec2(0.18, 0.0);
		body = panel(body, button, vec2(0.031, 0.012), 0.003, plastic * 0.95, aa);
		float lamp = length(row - vec2(0.126, 0.0));
		body = mix(vec3(0.084), body, smoothstep(0.007 - aa, 0.007 + aa, lamp));
		body += vec3(0.27, 1.0, 0.41) * (1.0 - smoothstep(0.003 - aa, 0.005 + aa, lamp) + 0.3 * exp(-lamp * 135.0));
	}
	return body + grain * 0.047;
}
