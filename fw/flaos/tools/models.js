// Writes gen/models.c: icons and wireframes of the apps. Run: node tools/models.js > gen/models.c
/* wireframe engine: an edge is a pair of [x, y, z] points, y goes down, z goes away */
const TAU = Math.PI * 2;
const loop = (p) => p.map((a, i) => [a, p[(i + 1) % p.length]]);
const chain = (p) => p.slice(1).map((a, i) => [p[i], a]);
const at = (p, z) => p.map(([x, y]) => [x, y, z]);
const ext = (p, d, z = 0) => [...loop(at(p, z - d / 2)), ...loop(at(p, z + d / 2)), ...p.map(([x, y]) => [[x, y, z - d / 2], [x, y, z + d / 2]])];
const rect = (x, y, w, h) => [[x, y], [x + w, y], [x + w, y + h], [x, y + h]];
const circ = (x, y, r, n = 20) => Array.from({ length: n }, (_, i) => [x + r * Math.cos(i / n * TAU), y + r * Math.sin(i / n * TAU)]);
const grid = (x, y, w, h, c, r, g, z) => Array.from({ length: c * r }, (_, i) => loop(at(rect(x + (i % c) * (w + g), y + Math.floor(i / c) * (h + g), w, h), z))).flat();
const lathe = (p, n = 14) => {
const R = p.map(([r, y]) => circ(0, 0, r, n).map(([x, z]) => [x, y, z]));
return [...R.flatMap(loop), ...R.slice(1).flatMap((q, i) => q.map((a, k) => [R[i][k], a]))];
};
const ball = (r, n = 16, m = 9) => lathe(Array.from({ length: m + 1 }, (_, i) => [r * Math.sin(i / m * Math.PI), -r * Math.cos(i / m * Math.PI)]), n);
const project = (p, v) => { const [x, y, z] = spin(p, v.ry, v.rx), f = 620 / (620 + z) * v.s; return [v.x + x * f, v.y + y * f, z]; };
const trace = (edges, v, far, near, glow) => {
const d = ['', ''];
for (const [a, b] of edges) {
const A = project(a, v), B = project(b, v);
d[A[2] + B[2] > 0 ? 0 : 1] += `M${A[0].toFixed(1)} ${A[1].toFixed(1)}L${B[0].toFixed(1)} ${B[1].toFixed(1)}`;
}
[[far, d[0]], [near, d[1]], [glow, d[1]]].forEach(([e, t]) => e && e.current && e.current.setAttribute('d', t));
};
const MODEL = {
console: () => [...ext(rect(-95, -66, 190, 122), 18), ...loop(at(rect(-84, -56, 168, 102), -10)), ...chain(at([[-62, -32], [-36, -8], [-62, 16]], -10)), ...chain(at([[-22, 18], [22, 18]], -10)), ...ext([[-18, 56], [18, 56], [34, 84], [-34, 84]], 30)],
chat: () => ball(84, 18, 11),
games: () => [...ext(rect(-110, -46, 220, 92), 24), ...ext([[-84, -10], [-84, -26], [-66, -26], [-66, -10], [-50, -10], [-50, 8], [-66, 8], [-66, 24], [-84, 24], [-84, 8], [-100, 8], [-100, -10]].map(([x, y]) => [x + 4, y + 1]), 8, -16), ...ext(circ(48, 6, 15), 8, -16), ...ext(circ(86, 6, 15), 8, -16), ...ext(rect(-26, 6, 22, 8), 5, -14), ...ext(rect(2, 6, 22, 8), 5, -14)],
poisk: () => {
const q = [[-60, 26], [60, 26], [60, -18], [-60, 10]], L = q.map(([z, y]) => [-118, y, z]), R = q.map(([z, y]) => [118, y, z]), up = (z) => 10 - (z + 60) / 120 * 28, K = [];
for (let r = 0; r < 4; r++) for (let c = 0; c < 13; c++) { const x = -102 + c * 16, z = -48 + r * 17; K.push(...loop([[x, up(z) - 3, z], [x + 12, up(z) - 3, z], [x + 12, up(z + 13) - 3, z + 13], [x, up(z + 13) - 3, z + 13]])); }
return [...loop(L), ...loop(R), ...L.map((a, i) => [a, R[i]]), ...K];
},
lora: () => {
const E = [], q = (y) => { const w = 6 + (y + 60) / 150 * 36; return [[-w, y, -w], [w, y, -w], [w, y, w], [-w, y, w]]; };
for (let y = 90, k = 0; k < 6; k++, y -= 30) { const a = q(y); E.push(...loop(a)); if (k < 5) { const b = q(y - 30); a.forEach((p, i) => E.push([p, b[i]], [p, b[(i + 1) % 4]])); } }
[28, 54, 80].forEach((r) => E.push(...loop(circ(0, 0, r, 28).map(([x, z]) => [x, -72, z]))));
return [...E, [[0, -60, 0], [0, -96, 0]]];
},
notes: () => [0, 1, 2].flatMap((k) => [...loop(at(rect(-58 + k * 8, -80 + k * 8, 110, 146), k * 26 - 26)), ...(k ? [] : [0, 1, 2, 3, 4].flatMap((i) => chain(at([[-44, -54 + i * 22], [i === 4 ? 0 : 38, -54 + i * 22]], -26))))]),
files: () => [...ext([[-56, -82], [30, -82], [44, -62], [44, -30], [56, -16], [56, 82], [-56, 82]], 12), ...grid(-46, -70, 9, 30, 6, 1, 4, 7), ...loop(at(rect(-42, -8, 80, 70), -7))],
settings: () => [...ext(Array.from({ length: 40 }, (_, i) => { const r = i % 4 < 2 ? 88 : 66; return [r * Math.cos(i / 40 * TAU), r * Math.sin(i / 40 * TAU)]; }), 30), ...ext(circ(0, 0, 30), 30)],
clock: () => [...ext(circ(0, 0, 88, 36), 18), ...Array.from({ length: 12 }, (_, i) => { const a = i / 12 * TAU; return [[72 * Math.cos(a), 72 * Math.sin(a), -9], [82 * Math.cos(a), 82 * Math.sin(a), -9]]; }), [[0, 0, -12], [15, -42, -12]], [[0, 0, -12], [-55, 32, -12]]],
calc: () => [...ext(rect(-58, -88, 116, 176), 20), ...loop(at(rect(-46, -76, 92, 34), -11)), ...grid(-46, -30, 17, 19, 4, 4, 8, -12)],
calendar: () => [...ext(rect(-88, -70, 176, 144), 12), ...grid(-78, -34, 18, 18, 7, 4, 5, -7), ...ext(rect(-54, -84, 8, 26), 16), ...ext(rect(46, -84, 8, 26), 16)],
weather: () => ext([[-80, 34], [-96, 10], [-82, -14], [-54, -18], [-42, -48], [-10, -60], [20, -46], [30, -22], [58, -26], [82, -6], [84, 18], [66, 34]], 54),
book: () => [-1, 1].flatMap((k) => [...loop([[0, -66, 0], [92 * k, -66, -34], [92 * k, 66, -34], [0, 66, 0]]), ...loop([[0, -66, 10], [94 * k, -66, -22], [94 * k, 66, -22], [0, 66, 10]]), ...[0, 1, 2, 3, 4, 5].map((i) => [[14 * k, -44 + i * 17, -5], [78 * k, -44 + i * 17, -29]])]),
gps: () => [...ball(78, 16, 8), ...lathe([[0, -80], [12, -104], [12, -112], [0, -122]], 8)],
remote: () => [...ext(rect(-34, -92, 68, 184), 22), ...ext(circ(0, -48, 22), 6, -13), ...grid(-22, -10, 11, 13, 3, 4, 6, -12)],
nfc: () => [...ext(rect(-96, -60, 192, 120), 5), ...[0, 1, 2, 3, 4].flatMap((k) => loop(at(rect(-84 + k * 8, -48 + k * 8, 168 - k * 16, 96 - k * 16), -3))), ...loop(at(rect(-12, -10, 24, 20), -3))],
sensor: () => lathe([[0, -96], [12, -90], [12, 24], [28, 42], [32, 60], [24, 80], [0, 90]], 14),
timer: () => [...lathe([[46, -76], [42, -46], [26, -18], [5, 0], [26, 18], [42, 46], [46, 76]], 14), ...lathe([[56, -86], [56, -76]], 14), ...lathe([[56, 76], [56, 86]], 14)],
cart: () => [...ext([[-62, -70], [62, -70], [62, 56], [44, 56], [44, 74], [-44, 74], [-44, 56], [-62, 56]], 20), ...loop(at(rect(-44, -56, 88, 74), -11)), ...grid(-38, 60, 5, 12, 8, 1, 5, 0)],
cartgb: () => [...ext([[-54, -62], [54, -62], [54, 50], [46, 62], [-54, 62]], 14), ...loop(at(rect(-38, -34, 76, 66), -8)), ...chain(at([[-54, -48], [54, -48]], -7))]
};
const ICON = {
console: 'M4 6l6 6-6 6M12 18h8',
chat: 'M4 5h16v11H9l-5 4z',
games: 'M3 7h18v10H3zM8 10v4M6 12h4M15 12h.5M18 12h.5',
poisk: 'M2 16l3-8h14l3 8v3H2zM6 11h12M5 14h14',
lora: 'M12 10l-5 11M12 10l5 11M9 17h6M7 13a7 7 0 0 1 0-9M17 4a7 7 0 0 1 0 9',
notes: 'M6 3h9l4 4v14H6zM9 11h7M9 15h7',
files: 'M6 3h9l3 4v14H6zM9 6v4M12 6v4',
settings: 'M4 7h9M17 7h3M13 4v6h4V4zM4 17h3M11 17h9M7 14v6h4v-6z',
clock: 'M12 3a9 9 0 1 0 0 18a9 9 0 1 0 0-18M12 7v5l3 2',
calc: 'M5 3h14v18H5zM8 7h8M8 12h2M14 12h2M8 16h2M14 16h2',
calendar: 'M4 5h16v16H4zM4 10h16M8 3v4M16 3v4',
weather: 'M6 18l-3-4 3-5h3l3-4h4l2 5 3 2v4l-2 2z',
book: 'M12 6L4 4v14l8 2 8-2V4zM12 6v14',
gps: 'M12 21L5 11l3-7h8l3 7zM10 9h4v3h-4z',
remote: 'M8 3h8v18H8zM11 7h2M11 12h2M11 16h2',
nfc: 'M3 6h18v12H3zM6 9h12v6H9v-3h6',
sensor: 'M10 3h4v11l2 3-2 4h-4l-2-4 2-3zM12 9v8',
timer: 'M6 3h12M6 21h12M8 3v4l8 10v4M16 3v4L8 17v4',
};
/* SVG path to line segments: M L H V Z A, upper and lower case, round arcs only */
const flat = (d) => {
const t = d.match(/[a-zA-Z]|-?(?:\d+\.?\d*|\.\d+)/g), out = [];
let i = 0, c, x = 0, y = 0, sx = 0, sy = 0;
const n = () => +t[i++], to = (X, Y) => { out.push([x, y, X, Y]); x = X; y = Y; };
while (i < t.length) {
if (/[a-z]/i.test(t[i])) c = t[i++];
const r = c === c.toLowerCase(), C = c.toUpperCase();
if (C === 'Z') to(sx, sy);
else if (C === 'H') to((r ? x : 0) + n(), y);
else if (C === 'V') to(x, (r ? y : 0) + n());
else if (C === 'M') { const X = n(), Y = n(); x = sx = (r ? x : 0) + X; y = sy = (r ? y : 0) + Y; c = r ? 'l' : 'L'; }
else if (C === 'L') { const X = n(), Y = n(); to((r ? x : 0) + X, (r ? y : 0) + Y); }
else if (C === 'A') {
const R = n(); n(); n(); const big = n(), sw = n(), ex = n() + (r ? x : 0), ey = n() + (r ? y : 0);
const dx = ex - x, dy = ey - y, q = Math.hypot(dx, dy), h = Math.sqrt(Math.max(0, R * R - q * q / 4)) * (big === sw ? -1 : 1);
const cx = (x + ex) / 2 - h * dy / q, cy = (y + ey) / 2 + h * dx / q;
const a = Math.atan2(y - cy, x - cx); let b = Math.atan2(ey - cy, ex - cx) - a;
if (sw && b < 0) b += TAU; if (!sw && b > 0) b -= TAU;
const m = Math.ceil(Math.abs(b) / .5);
for (let k = 1; k <= m; k++) to(cx + R * Math.cos(a + b * k / m), cy + R * Math.sin(a + b * k / m));
} else throw new Error(c);
}
return out;
};
const b8 = (v) => Math.max(-127, Math.min(127, Math.round(v)));
const L = ['/* Generated by tools/models.js, do not edit. */', '#include "../src/models.h"'], T = [];
for (const id in ICON) {
const e = MODEL[id]().map((q) => q.flat().map(b8)), k = flat(ICON[id]).map((q) => q.map((v) => b8(v * 5)));
L.push(`static const int8_t e_${id}[][6] = {${e.map((q) => `{${q}}`)}};`, `static const int8_t i_${id}[][4] = {${k.map((q) => `{${q}}`)}};`);
T.push(`{"${id}", e_${id}, ${e.length}, i_${id}, ${k.length}},`);
}
console.log([...L, 'const model_t models[] = {', ...T, '{0}};'].join('\n'));
