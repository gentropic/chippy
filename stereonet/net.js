// The stereonet's geometry: a Schmidt (equal-area, lower-hemisphere) net, and plotting planes and lines on it.
// Net coordinates: x east, y north, z down; a direction plots at (x, y) / sqrt(1 + z), so the primitive (horizontal)
// has radius 1 and the vertical plots at the centre. Canvas helpers draw into a square 2D context of side `s`.

const D = Math.PI / 180;

/** Unit vector (x east, y north, z down) of a line with this trend and plunge (degrees). */
export const lineVec = (trend, plunge) => [Math.sin(trend * D) * Math.cos(plunge * D), Math.cos(trend * D) * Math.cos(plunge * D), Math.sin(plunge * D)];

/** Equal-area projection of a lower-hemisphere direction to the unit disc (a direction pointing up is flipped). */
export function project([x, y, z]) {
  if (z < 0) { x = -x; y = -y; z = -z; }
  const k = 1 / Math.sqrt(1 + z);
  return [x * k, y * k];
}

/** Points along a plane's great circle (dip direction, dip in degrees), lower hemisphere, as net coordinates. */
export function greatCircle(dipDir, dip, n = 90) {
  const strike = lineVec(dipDir - 90, 0), down = lineVec(dipDir, dip), out = [];
  for (let i = 0; i <= n; i++) { const t = Math.PI * i / n, c = Math.cos(t), s = Math.sin(t);
    out.push(project([strike[0] * c + down[0] * s, strike[1] * c + down[1] * s, strike[2] * c + down[2] * s])); }
  return out;
}

/** The pole to a plane (dip direction, dip). */
export const pole = (dipDir, dip) => project(lineVec(dipDir + 180, 90 - dip));

// The net itself: great circles through N and S every 2 degrees, small circles about the N-S axis every 2 degrees.
function netLines(step = 2) {
  const lines = [], N = [0, 1, 0];
  for (let a = step; a < 180; a += step) {   // great circles through N-S: the plane holding N and a line in the E-W vertical plane
    const v = [Math.cos(a * D), 0, Math.sin(a * D)], pts = [];
    // as on printed nets, the 2-degree great circles stop at the 80-degree small circles; the 10-degree ones run to the poles
    const major = a % 10 === 0, t0 = major ? 0 : 10;
    for (let i = t0; i <= 180 - t0; i++) { const t = Math.PI * i / 180; pts.push(project([N[0] * Math.cos(t) + v[0] * Math.sin(t), N[1] * Math.cos(t), v[2] * Math.sin(t)])); }
    lines.push({ pts, major });
  }
  for (let a = step; a < 90; a += step) for (const sgn of [1, -1]) {   // small circles: cones of half-angle a about N and about S
    const pts = [];
    for (let i = 0; i <= 90; i++) { const s = Math.PI * i / 90;
      pts.push(project([Math.sin(a * D) * Math.cos(s), sgn * Math.cos(a * D), Math.sin(a * D) * Math.sin(s)])); }
    lines.push({ pts, major: a % 10 === 0 });
  }
  return lines;
}
const NET = netLines();

/** Draw the printed net: paper colour, the 2-degree grid (10s darker), the primitive, the N-S and E-W diameters, and the rim ticks. */
export function drawNet(x, s, { paper = '#f4f1e8', ink = '#3a3946', minor = 'rgba(58,57,70,0.5)', margin = 0.04 } = {}) {
  const R = s / 2 * (1 - margin), c = s / 2, P = ([u, v]) => [c + u * R, c - v * R];
  x.fillStyle = paper; x.fillRect(0, 0, s, s);
  x.lineCap = 'round';
  for (const major of [false, true]) {
    x.strokeStyle = major ? ink : minor; x.lineWidth = s * (major ? 0.0016 : 0.0008);
    x.beginPath();
    for (const l of NET) if (l.major === major) l.pts.forEach((p, i) => { const [px, py] = P(p); i ? x.lineTo(px, py) : x.moveTo(px, py); });
    x.stroke();
  }
  x.strokeStyle = ink; x.lineWidth = s * 0.0016;
  x.beginPath(); x.moveTo(c, c - R); x.lineTo(c, c + R); x.moveTo(c - R, c); x.lineTo(c + R, c); x.stroke();
  x.lineWidth = s * 0.0024; x.beginPath(); x.arc(c, c, R, 0, 2 * Math.PI); x.stroke();
  for (let a = 0; a < 360; a += 10) {   // rim ticks every 10 degrees, outward
    const t = a * D, l = a % 90 === 0 ? 0.035 : 0.018;
    x.lineWidth = s * 0.0016; x.beginPath(); x.moveTo(c + Math.sin(t) * R, c - Math.cos(t) * R); x.lineTo(c + Math.sin(t) * R * (1 + l), c - Math.cos(t) * R * (1 + l)); x.stroke();
  }
}

/** Pencil helpers for the overlay: graphite strokes with a little wobble (seeded), in net coordinates. */
export function pencil(x, s, pts, { width = 0.0022, alpha = 0.75, seed = 1, margin = 0.04, upTo = 1 } = {}) {
  const R = s / 2 * (1 - margin), c = s / 2, n = Math.max(2, Math.round(pts.length * upTo));
  let r = seed; const rnd = () => { r = (r * 16807) % 2147483647; return (r - 1) / 2147483646 - 0.5; };
  x.strokeStyle = `rgba(52,52,60,${alpha})`; x.lineWidth = s * width; x.lineCap = 'round'; x.lineJoin = 'round';
  x.beginPath();
  pts.slice(0, n).forEach(([u, v], i) => { const px = c + u * R + rnd() * s * 0.0012, py = c - v * R + rnd() * s * 0.0012; i ? x.lineTo(px, py) : x.moveTo(px, py); });
  x.stroke();
}
export function dot(x, s, [u, v], { r = 0.009, margin = 0.04, color = 'rgba(52,52,60,0.85)' } = {}) {
  const R = s / 2 * (1 - margin), c = s / 2;
  x.fillStyle = color; x.beginPath(); x.arc(c + u * R, c - v * R, s * r, 0, 2 * Math.PI); x.fill();
}
