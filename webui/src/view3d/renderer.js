// A small WebGL line renderer: no dependencies, one shader, drawn only when asked (no render loop).
//
// A scene is { bg: [r, g, b], camera (camera.js), groups: [group] }. A group is a named set of 3D line segments:
//   name        a label (line art names the machine's parts)
//   lines       Float32Array of x, y, z pairs: each two points are one segment (gl.LINES)
//   color       [r, g, b, a], 0..1
//   tint        optional { z: [z0, z1], color }: the colour shades from `color` at z0 to tint.color at z1 (depth)
//   ranges      optional [{ start, count, color?, tint? }]: draw only these segments (counted in segments), each
//               with its own style, instead of the whole group in one (a running job's cut part, say)
//   matrix      optional 4 × 4 transform (math.js), so a part can move without rebuilding its lines
//   tris        optional Float32Array of triangles (x, y, z triples) for the hidden-line pass: drawn before every
//               line, so lines behind them are hidden. fill: [r, g, b, a] paints them; without it they only hide.
//   hidden      true leaves the group out
// Buffers are made once per Float32Array (by identity), so keep the same arrays between draws and only swap
// ranges, matrix or colours; arrays that leave the scene are freed at the next draw.
import { matrices } from "./camera.js";
import { mul } from "./math.js";

const VS = "attribute vec3 p;uniform mat4 m;uniform vec4 a,b;uniform vec2 z;varying vec4 c;" +
  "void main(){gl_Position=m*vec4(p,1.);c=mix(a,b,clamp((p.z-z.x)/(z.y-z.x),0.,1.));}";
const FS = "precision mediump float;varying vec4 c;void main(){gl_FragColor=c;}";

// null when the browser has no WebGL
export function createRenderer(canvas, { onLost } = {}) {
  let gl, prog, u, bufs = new Map(), scene = null, raf = 0, lost = false;
  const init = () => {
    gl = canvas.getContext("webgl", { antialias: true, alpha: false });
    if (!gl) return false;
    const sh = (type, src) => { const s = gl.createShader(type); gl.shaderSource(s, src); gl.compileShader(s); gl.attachShader(prog, s); };
    prog = gl.createProgram();
    sh(gl.VERTEX_SHADER, VS); sh(gl.FRAGMENT_SHADER, FS);
    gl.bindAttribLocation(prog, 0, "p");
    gl.linkProgram(prog);
    gl.useProgram(prog);
    u = Object.fromEntries(["m", "a", "b", "z"].map(n => [n, gl.getUniformLocation(prog, n)]));
    gl.enableVertexAttribArray(0);
    gl.enable(gl.DEPTH_TEST);
    gl.enable(gl.BLEND);
    gl.blendFunc(gl.SRC_ALPHA, gl.ONE_MINUS_SRC_ALPHA);
    gl.polygonOffset(1, 1);   // triangles sit a hair behind the lines on their own edges
    return true;
  };
  if (!init()) return null;

  const buffer = (arr, used) => {
    let b = bufs.get(arr);
    if (!b) { b = gl.createBuffer(); gl.bindBuffer(gl.ARRAY_BUFFER, b); gl.bufferData(gl.ARRAY_BUFFER, arr, gl.STATIC_DRAW); bufs.set(arr, b); }
    used.add(arr);
    gl.bindBuffer(gl.ARRAY_BUFFER, b);
    gl.vertexAttribPointer(0, 3, gl.FLOAT, false, 0, 0);
  };
  const style = (color, tint) => {
    gl.uniform4fv(u.a, color);
    gl.uniform4fv(u.b, tint ? tint.color : color);
    gl.uniform2fv(u.z, tint && tint.z[1] !== tint.z[0] ? tint.z : [0, 1]);
  };

  function draw() {
    raf = 0;
    if (lost || !scene) return;
    const dpr = Math.min(devicePixelRatio || 1, 2), w = Math.round(canvas.clientWidth * dpr), h = Math.round(canvas.clientHeight * dpr);
    if (!w || !h) return;
    if (canvas.width !== w || canvas.height !== h) { canvas.width = w; canvas.height = h; }
    gl.viewport(0, 0, w, h);
    const [r, g, b] = scene.bg;
    gl.clearColor(r, g, b, 1);
    gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);
    const vp = matrices(scene.camera, w / h), used = new Set();
    const groups = scene.groups.filter(g => g && !g.hidden);
    const at = (g) => gl.uniformMatrix4fv(u.m, false, g.matrix ? mul(vp, g.matrix) : vp);
    // Hidden-line pass: the solid parts first, filled or depth only
    gl.enable(gl.POLYGON_OFFSET_FILL);
    for (const g of groups) {
      if (!g.tris?.length) continue;
      at(g); buffer(g.tris, used); style(g.fill || [0, 0, 0, 1]);
      gl.colorMask(!!g.fill, !!g.fill, !!g.fill, !!g.fill);
      gl.drawArrays(gl.TRIANGLES, 0, g.tris.length / 3);
    }
    gl.colorMask(true, true, true, true);
    gl.disable(gl.POLYGON_OFFSET_FILL);
    for (const g of groups) {
      if (!g.lines?.length) continue;
      at(g); buffer(g.lines, used);
      for (const p of g.ranges || [{ start: 0, count: g.lines.length / 6 }]) {
        if (p.count <= 0) continue;
        style(p.color || g.color, p.tint !== undefined ? p.tint : g.tint);
        gl.drawArrays(gl.LINES, p.start * 2, p.count * 2);
      }
    }
    for (const [arr, buf] of bufs) if (!used.has(arr)) { gl.deleteBuffer(buf); bufs.delete(arr); }
  }
  const request = () => { if (!raf && !lost) raf = requestAnimationFrame(draw); };

  // A lost context (the GPU reset, or too many pages using WebGL) comes back by itself: redraw then
  const onLostEv = (e) => { e.preventDefault(); lost = true; cancelAnimationFrame(raf); raf = 0; bufs = new Map(); onLost?.(true); };
  const onBack = () => { lost = false; init(); onLost?.(false); request(); };
  canvas.addEventListener("webglcontextlost", onLostEv);
  canvas.addEventListener("webglcontextrestored", onBack);
  const ro = new ResizeObserver(request);
  ro.observe(canvas);

  return {
    // Show this scene at the next frame
    draw(s) { scene = s; request(); },
    destroy() {
      cancelAnimationFrame(raf); ro.disconnect();
      canvas.removeEventListener("webglcontextlost", onLostEv);
      canvas.removeEventListener("webglcontextrestored", onBack);
      if (!lost) { for (const b of bufs.values()) gl.deleteBuffer(b); gl.deleteProgram(prog); }
      bufs.clear(); scene = null;
      gl.getExtension("WEBGL_lose_context")?.loseContext();   // free the context now, not when the page is collected
    }
  };
}
