'use strict';
/* Surround demo. The engine plays the sounds; this page only draws them and never makes sound itself.
   Where a sound is comes from the score, at the engine's own clock (what is heard now). How bright a
   speaker is comes from the level measured on that channel, so the picture shows what really plays. */
(() => {
const NAMES = ['Front left', 'Front right', 'Centre', 'Subwoofer', 'Rear left', 'Rear right'];
const TINT = ['#3cc7e3', '#3cc7e3', '#f2b33d', '#f06b8f', '#4fd18b', '#4fd18b'];
const SIZE = [[.15, .15, .42, 0], [.15, .15, .42, 0], [.36, .12, .13, .10], [.25, .25, .25, 0], [.13, .12, .34, 0], [.13, .12, .34, 0]];   // width, depth, height, foot; 1 = distance of the speakers
const SEEN = 0.020;                        // a frame is seen about this long after it is drawn
const RAD = Math.PI / 180, HIST = 128, FLOOR_OBJ = 24, SHOCKS = 8;
const mix = (a, b, u) => a + (b - a) * u, smooth = (a, b, x) => { const u = clamp((x - a) / (b - a), 0, 1); return u * u * (3 - 2 * u); };
const lin = hex => [1, 3, 5].map(i => (parseInt(hex.substr(i, 2), 16) / 255) ** 2.2);
const mixW = (c, u) => [mix(c[0], 1, u), mix(c[1], 1, u), mix(c[2], 1, u)];
const TINTS = TINT.map(lin);
const calm = matchMedia('(prefers-reduced-motion: reduce)');
const root = $('#demo');

// ---------------------------------------------------------------------------------------------
// score: the same interpolation as the engine (demo.h, Pose)
// ---------------------------------------------------------------------------------------------
const pose = { a: 0, d: 1, w: 0, g: 0, seg: 0 };
function poseAt(keys, t) {                          // key: time, jump, then value and slope of angle, distance, spread, gain, LFE
  let hi = 0; while (hi < keys.length && keys[hi][0] <= t) hi++;
  pose.seg = hi;
  if (hi === 0 || hi === keys.length || keys[hi][1]) { const k = keys[hi ? hi - 1 : 0]; pose.a = k[2]; pose.d = k[4]; pose.w = k[6]; pose.g = k[8]; return pose; }
  const a = keys[hi - 1], b = keys[hi], h = b[0] - a[0], u = (t - a[0]) / h, u2 = u * u, u3 = u2 * u;
  const f = c => (2 * u3 - 3 * u2 + 1) * a[c] + (u3 - 2 * u2 + u) * h * a[c + 1] + (3 * u2 - 2 * u3) * b[c] + (u3 - u2) * h * b[c + 1];
  pose.a = f(2); pose.d = f(4); pose.w = f(6); pose.g = f(8); return pose;
}
// brightness of a sound from its real level curve, 0..1
const envDb = (o, i) => o.env.charCodeAt(i) - 105;                                     // '#' = -70 dB, 1 dB per step
function bright(o, t, gain) {
  const p = t - o.start; if (p < 0 || p > o.len) return 0;
  let i = p / show.envStep; if (o.loop) i %= o.env.length;
  const k = Math.min(o.env.length - 1, i | 0), n = Math.min(o.env.length - 1, k + 1);
  return clamp((mix(envDb(o, k), envDb(o, n), i - k) + gain + 0.6 * o.gain + 44) / 32, 0, 1) * smooth(0, .05, p) * smooth(0, .15, o.len - p);
}
function prepare(d) {
  for (const o of [...d.objects, ...d.free]) {
    o.rgb = lin(o.color); o.hits = [];
    if (o.look !== 'drum' && o.look !== 'spark' && o.look !== 'wave') continue;
    for (let i = 0, last = -9; i < o.env.length; i++) {          // onsets: the level jumps up
      const now = envDb(o, i), was = i > 1 ? Math.min(envDb(o, i - 1), envDb(o, i - 2)) : -70;
      if (now <= -34 || now - was <= 7 || i - last <= 5) continue;
      let peak = now; for (let k = 1; k < 4 && i + k < o.env.length; k++) peak = Math.max(peak, envDb(o, i + k));
      o.hits.push({ t: o.start + i * d.envStep, v: clamp((peak + 32) / 26, .15, 1) }); last = i;
    }
  }
  return d;
}

// ---------------------------------------------------------------------------------------------
// the room: real speaker positions around the seat, 1 = average distance of the main speakers
// ---------------------------------------------------------------------------------------------
const spk = Array.from({ length: 6 }, () => ({ x: 0, z: 1, r: 1, a: 0 }));
let ringPts = [];
function layout() {
  const r = (state && state.room && state.room.spk) ? state.room : DEFAULT_ROOM, main = [0, 1, 2, 4, 5];
  const p = r.spk.map(([x, y]) => [x - r.lx, r.ly - y]), unit = Math.max(.3, main.reduce((s, i) => s + Math.hypot(...p[i]), 0) / 5);
  spk.forEach((s, i) => { const a = Math.atan2(p[i][0], p[i][1]), d = clamp(Math.hypot(...p[i]) / unit, .35, 2); s.x = d * Math.sin(a); s.z = d * Math.cos(a); s.r = d; s.a = a / RAD; });
  ringPts = main.map(i => [((spk[i].a % 360) + 360) % 360, spk[i].r]).sort((a, b) => a[0] - b[0]);
}
// distance of the speakers in that direction, so "at the speakers" is also drawn there
function reach(deg) {
  const a = ((deg % 360) + 360) % 360, n = ringPts.length;
  for (let i = 0; i < n; i++) {
    const p = ringPts[i], q = ringPts[(i + 1) % n], w = (i + 1 < n ? q[0] : q[0] + 360) - p[0], x = a - p[0] + (a < p[0] ? 360 : 0);
    if (x <= w && w > 0) return mix(p[1], q[1], smooth(0, 1, x / w));
  }
  return 1;
}
const pt = [0, 0, 0];
function place(a, d, phase) {
  const r = d * reach(d < 0 ? a + 180 : a); pt[0] = r * Math.sin(a * RAD); pt[2] = r * Math.cos(a * RAD);
  pt[1] = .20 + .03 * Math.sin(phase) + .26 * (1 - smooth(0, .8, Math.abs(d))); return pt;
}

// ---------------------------------------------------------------------------------------------
// camera behind and above the seat, framed so that every speaker is always in view
// ---------------------------------------------------------------------------------------------
const cam = { eye: [0, 1, -2], r: [1, 0, 0], u: [0, 1, 0], f: [0, 0, 1], F: 1, cx: 0, cy: 0 }, out = [0, 0, 0];
const dot = (a, x, y, z) => a[0] * x + a[1] * y + a[2] * z;
function project(x, y, z) {
  x -= cam.eye[0]; y -= cam.eye[1]; z -= cam.eye[2]; const d = Math.max(.05, dot(cam.f, x, y, z));
  out[2] = cam.F / d; out[0] = cam.cx + dot(cam.r, x, y, z) * out[2]; out[1] = cam.cy - dot(cam.u, x, y, z) * out[2]; return out;
}
function aim(W, H, yaw, pitch, tx, tz, zoom) {
  const sy = Math.sin(yaw), cy = Math.cos(yaw), sp = Math.sin(pitch), cp = Math.cos(pitch), narrow = W < H * 1.1;
  cam.F = H * 2.1; cam.r = [cy, 0, -sy]; cam.u = [sy * sp, cp, cy * sp]; cam.f = [sy * cp, -sp, cy * cp]; cam.cx = W / 2; cam.cy = H / 2;
  const mx = narrow ? W * .10 : W * .13, top = H * .13, bottom = H * (narrow ? .30 : .20), box = [0, 0, 0, 0];
  const at = D => {
    cam.eye = [tx - cam.f[0] * D, .12 - cam.f[1] * D, tz - cam.f[2] * D]; box[0] = box[1] = 1e9; box[2] = box[3] = -1e9;
    spk.forEach((s, i) => { for (const y of [0, SIZE[i][2] + SIZE[i][3]]) { const p = project(s.x, y, s.z); box[0] = Math.min(box[0], p[0]); box[2] = Math.max(box[2], p[0]); box[1] = Math.min(box[1], p[1]); box[3] = Math.max(box[3], p[1]); } });
    return box[2] - box[0] <= W - 2 * mx && box[3] - box[1] <= H - top - bottom;
  };
  let lo = 2, hi = 24; for (let i = 0; i < 14; i++) { const m = (lo + hi) / 2; if (at(m)) hi = m; else lo = m; }
  at(hi * zoom); cam.cx += W / 2 - (box[0] + box[2]) / 2; cam.cy += (top + H - bottom) / 2 - (box[1] + box[3]) / 2;
}
// where the mouse points, at the height of the sounds
function ground(px, py) {
  const a = (px - cam.cx) / cam.F, b = -(py - cam.cy) / cam.F, d = [0, 1, 2].map(i => cam.f[i] + cam.r[i] * a + cam.u[i] * b);
  const s = (.2 - cam.eye[1]) / Math.min(-.02, d[1]); return [cam.eye[0] + d[0] * s, cam.eye[2] + d[2] * s];
}

// ---------------------------------------------------------------------------------------------
// drawing: one batch of light sprites, ribbons and faces on top of a floor shader, HDR with bloom
// ---------------------------------------------------------------------------------------------
const VS = `#version 300 es
in vec2 p; in vec2 q; in vec4 c; in float m; uniform vec2 S; out vec2 v; out vec4 k; flat out int w;
void main(){ v=q; k=c; w=int(m+.5); gl_Position=vec4(p.x/S.x*2.-1.,1.-p.y/S.y*2.,0.,1.); }`;
const FULL = `#version 300 es
in vec2 p; void main(){ gl_Position=vec4(p,0.,1.); }`;
const FS = `#version 300 es
precision highp float; in vec2 v; in vec4 k; flat in int w; uniform float T; out vec4 o;
float h(vec2 p){ p=fract(p*vec2(123.34,456.21)); p+=dot(p,p+45.32); return fract(p.x*p.y); }
float n(vec2 p){ vec2 i=floor(p),f=fract(p); f=f*f*(3.-2.*f); return mix(mix(h(i),h(i+vec2(1,0)),f.x),mix(h(i+vec2(0,1)),h(i+vec2(1,1)),f.x),f.y); }
void main(){
  if(w==1){ o=vec4(k.rgb*k.a,k.a); return; }                                   // solid face
  if(w==2){                                                                    // curtain of light
    float a=n(vec2(v.x*.55+T*.11,T*.13)),b=n(vec2(v.x*2.3-T*.21,v.y*.7-T*.17)),r=n(vec2(v.x*8.+T*.3,3.)),y=v.y/(.45+.9*a);
    float g=smoothstep(0.,.05,v.y)*exp(-y*2.6)*(.25+.9*b)*(.65+.5*r)*smoothstep(1.,.6,v.y)+.5*exp(-v.y*34.)*(.5+.5*b);
    o=vec4(k.rgb*k.a*g,0.); return; }
  float d=dot(v,v); if(w==3){ o=vec4(k.rgb*k.a*max(0.,1.-d),0.); return; }     // line
  float g=max(0.,(exp(-d*4.2)-.015)); if(w==4) g=g*.35+1.6*exp(-d*60.);        // glow, glow with a bright core
  o=vec4(k.rgb*k.a*g,0.);
}`;
const FLOOR = `#version 300 es
precision highp float; uniform vec2 S; uniform vec3 E,R,U,F; uniform vec3 C; uniform float T,M; uniform vec4 P[6]; uniform vec3 Q[6]; uniform sampler2D H;
uniform vec4 O[${FLOOR_OBJ}]; uniform vec3 K[${FLOOR_OBJ}]; uniform int N; uniform vec4 X[${SHOCKS}]; uniform vec3 Y[${SHOCKS}]; uniform float A; out vec4 o;
float line(float r,float at,float w){ float f=fwidth(r)*1.2; return smoothstep(w+f,w,abs(r-at))*min(1.,w/f+.25); }
void main(){
  vec2 px=vec2(gl_FragCoord.x,S.y-gl_FragCoord.y); vec3 d=normalize(F+R*(px.x-C.x)/C.z-U*(px.y-C.y)/C.z);
  float up=d.y; vec3 c=mix(vec3(.0042,.0052,.0105),vec3(.0012,.0014,.0032),smoothstep(-.25,.35,up));
  if(up<-.002){
    vec3 h=E-d*(E.y/up); vec2 p=h.xz; float r=length(p),fog=exp(-max(0.,r-1.1)*1.35);
    float an=atan(p.x,p.y),tick=abs(fract(an*5.7295780+.5)-.5)*r;
    float g=.5*line(r,.5,.0015)+line(r,1.,.002)+.35*line(r,1.5,.0015)+.6*smoothstep(.012,.0,tick)*smoothstep(.03,.0,abs(r-1.));
    c+=vec3(.035,.050,.085)*g*fog; c+=vec3(.006,.008,.016)*exp(-r*r*1.1);
    c+=vec3(.30,.42,.60)*(line(r,.085,.004)+.35*exp(-r*r*160.))*(.35+.5*A);    // the seat
    for(int i=0;i<6;i++){                                                      // sound leaving each speaker: the rings are its measured level a moment ago
      float q=distance(p,P[i].xy),back=q/1.15; float e=back<2.05?texture(H,vec2(back/2.1333+.004,(float(i)+.5)/6.)).r:0.;
      float rip=.62+(.40-.26*A)*cos(6.28318*(q*7.-T*M*3.2)); c+=Q[i]*(e*e*rip*.24*exp(-q*2.1)+P[i].z*P[i].z*.38*exp(-q*q*34.));
    }
    for(int i=0;i<N;i++){                                                      // sounds light the floor and mirror in it
      vec3 v=vec3(O[i].x,-O[i].y,O[i].z)-E; vec2 z=p-O[i].xz; float q=dot(z,z); vec3 x=cross(d,v); c+=K[i]*O[i].w*(.020/(.045+q*2.2)*exp(-q*2.4)+.10*exp(-dot(x,x)*130.));
    }
    for(int i=0;i<${SHOCKS};i++){ if(X[i].w<=0.) continue; float q=distance(p,X[i].xy),w=.035+.07*X[i].z,z=(q-X[i].z*1.25)/w; c+=Y[i]*X[i].w*exp(-z*z)*exp(-X[i].z*2.3)*fog*.55; }
    c=mix(vec3(.0024,.0030,.0062),c,clamp(fog*1.15,0.,1.));
  }
  for(int i=0;i<6;i++){                                                        // a beam above every speaker, as tall as it is loud
    vec2 g=d.xz,e=P[i].xy-E.xz; float t=dot(e,g)/dot(g,g); vec2 z=e-g*t; float y=E.y+d.y*t; if(t<0.) continue;
    c+=Q[i]*P[i].z*P[i].z*.38*exp(-dot(z,z)*(210.+260.*max(0.,y)))*exp(-max(0.,y-P[i].w)*(3.4-1.6*P[i].z))*smoothstep(-.02,.08,y);
  }
  o=vec4(c,1.);
}`;
const DOWN = `#version 300 es
precision highp float; uniform sampler2D I; uniform vec2 S; uniform float A; out vec4 o;
void main(){ vec2 t=gl_FragCoord.xy/S,e=.5/vec2(textureSize(I,0)); vec3 c=texture(I,t).rgb*4.+texture(I,t+e*2.).rgb+texture(I,t+e*vec2(-2,2)).rgb+texture(I,t+e*vec2(2,-2)).rgb+texture(I,t-e*2.).rgb; c/=8.;
  if(A>0.){ float l=max(c.r,max(c.g,c.b)); c*=l/(l+.35)/(1.+l*.06); } o=vec4(c,1.); }`;
const UP = `#version 300 es
precision highp float; uniform sampler2D I; uniform vec2 S; uniform float A; out vec4 o;
void main(){ vec2 t=gl_FragCoord.xy/S,e=1./vec2(textureSize(I,0)); vec3 c=texture(I,t).rgb*4.; c+=2.*(texture(I,t+vec2(e.x,0)).rgb+texture(I,t-vec2(e.x,0)).rgb+texture(I,t+vec2(0,e.y)).rgb+texture(I,t-vec2(0,e.y)).rgb);
  c+=texture(I,t+e).rgb+texture(I,t-e).rgb+texture(I,t+e*vec2(1,-1)).rgb+texture(I,t+e*vec2(-1,1)).rgb; o=vec4(c/16.*A,1.); }`;
const FINAL = `#version 300 es
precision highp float; uniform sampler2D I,B; uniform vec2 S; uniform float T,A; out vec4 o;
float h(vec2 p){ p=fract(p*vec2(443.897,441.423)+T); p+=dot(p,p+19.19); return fract(p.x*p.y); }
vec3 film(vec3 c){ return c*(2.51*c+.03)/(c*(2.43*c+.59)+.14); }
void main(){ vec2 t=gl_FragCoord.xy/S,q=t-.5; vec3 c=texture(I,t).rgb+texture(B,t).rgb*.42; c*=A*(1.-.95*dot(q,q)); float m=max(1e-5,max(c.r,max(c.g,c.b))); c=mix(film(c),c*(film(vec3(m)).r/m),.6);
  c=pow(clamp(c,0.,1.),vec3(1./2.2)); o=vec4(c+(h(gl_FragCoord.xy)-.5)*.012,1.); }`;
const QUADS = 9000;

class Light {                              // WebGL 2 renderer
  constructor(canvas) {
    const gl = this.gl = canvas.getContext('webgl2', { alpha: false, antialias: false, powerPreference: 'high-performance' }); if (!gl) throw new Error('no WebGL 2');
    this.canvas = canvas; const hdr = gl.getExtension('EXT_color_buffer_float') || gl.getExtension('EXT_color_buffer_half_float');
    this.format = hdr ? [gl.RGBA16F, gl.RGBA, gl.HALF_FLOAT] : [gl.RGBA8, gl.RGBA, gl.UNSIGNED_BYTE];
    const prog = (vs, fs) => {
      const p = gl.createProgram(); [[gl.VERTEX_SHADER, vs], [gl.FRAGMENT_SHADER, fs]].forEach(([t, src]) => { const s = gl.createShader(t); gl.shaderSource(s, src); gl.compileShader(s); if (!gl.getShaderParameter(s, gl.COMPILE_STATUS)) throw new Error(gl.getShaderInfoLog(s) || 'shader'); gl.attachShader(p, s); });
      gl.bindAttribLocation(p, 0, 'p'); gl.linkProgram(p); if (!gl.getProgramParameter(p, gl.LINK_STATUS)) throw new Error(gl.getProgramInfoLog(p) || 'program');
      const u = {}; return { p, at: n => u[n] || (u[n] = gl.getUniformLocation(p, n)) };
    };
    this.pBatch = prog(VS, FS); this.pFloor = prog(FULL, FLOOR); this.pDown = prog(FULL, DOWN); this.pUp = prog(FULL, UP); this.pFinal = prog(FULL, FINAL);
    this.v = new Float32Array(36 * QUADS); this.n = 0;
    this.vao = gl.createVertexArray(); this.vbo = gl.createBuffer(); gl.bindVertexArray(this.vao); gl.bindBuffer(gl.ARRAY_BUFFER, this.vbo); gl.bufferData(gl.ARRAY_BUFFER, this.v.byteLength, gl.DYNAMIC_DRAW);
    [['p', 2, 0], ['q', 2, 2], ['c', 4, 4], ['m', 1, 8]].forEach(([n, s, o]) => { const l = gl.getAttribLocation(this.pBatch.p, n); gl.enableVertexAttribArray(l); gl.vertexAttribPointer(l, s, gl.FLOAT, false, 36, o * 4); });
    const ix = new Uint16Array(6 * QUADS); for (let i = 0, k = 0; i < QUADS; i++) for (const j of [0, 1, 2, 2, 1, 3]) ix[k++] = i * 4 + j;
    gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, gl.createBuffer()); gl.bufferData(gl.ELEMENT_ARRAY_BUFFER, ix, gl.STATIC_DRAW);
    this.tri = gl.createVertexArray(); gl.bindVertexArray(this.tri); gl.bindBuffer(gl.ARRAY_BUFFER, gl.createBuffer()); gl.bufferData(gl.ARRAY_BUFFER, new Float32Array([-1, -1, 3, -1, -1, 3]), gl.STATIC_DRAW); gl.enableVertexAttribArray(0); gl.vertexAttribPointer(0, 2, gl.FLOAT, false, 0, 0);
    this.hist = this.texture(HIST, 6, [gl.R8, gl.RED, gl.UNSIGNED_BYTE]); this.maps = [];
  }
  texture(w, h, f) {
    const gl = this.gl, t = gl.createTexture(); gl.bindTexture(gl.TEXTURE_2D, t); gl.pixelStorei(gl.UNPACK_ALIGNMENT, 1); gl.texImage2D(gl.TEXTURE_2D, 0, f[0], w, h, 0, f[1], f[2], null);
    for (const [k, x] of [[gl.TEXTURE_MIN_FILTER, gl.LINEAR], [gl.TEXTURE_MAG_FILTER, gl.LINEAR], [gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE], [gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE]]) gl.texParameteri(gl.TEXTURE_2D, k, x);
    return t;
  }
  size(W, H) {
    const gl = this.gl; this.W = this.canvas.width = W; this.H = this.canvas.height = H; this.maps.forEach(m => { gl.deleteTexture(m.t); gl.deleteFramebuffer(m.f); }); this.maps = [];
    for (let i = 0, w = W, h = H; i < 7; i++) {        // 0 = scene, then ever smaller ones for the glow
      const t = this.texture(w, h, this.format), f = gl.createFramebuffer();
      gl.bindFramebuffer(gl.FRAMEBUFFER, f); gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, t, 0); this.maps.push({ t, f, w, h });
      w = Math.max(2, w >> 1); h = Math.max(2, h >> 1);
    }
  }
  begin() { this.n = 0; }
  vert(x, y, u, v, c, a, m) { const d = this.v, i = this.n; d[i] = x; d[i + 1] = y; d[i + 2] = u; d[i + 3] = v; d[i + 4] = c[0]; d[i + 5] = c[1]; d[i + 6] = c[2]; d[i + 7] = a; d[i + 8] = m; this.n += 9; }
  room(q) { return this.n + 36 * q <= this.v.length; }
  glow(x, y, r, c, a, core) { this.face([x - r, y - r, x + r, y - r, x - r, y + r, x + r, y + r], c, a, core ? 4 : 0); }
  ribbon(p, n, c) {                        // p: x, y, half width, brightness per point
    if (!this.room(n)) return; let ax = 0, ay = 0;
    for (let i = 0; i < n; i++) {
      const j = i * 4, a = Math.max(0, j - 4), b = Math.min(n * 4 - 4, j + 4), dx = p[b] - p[a], dy = p[b + 1] - p[a + 1], l = Math.hypot(dx, dy) || 1, nx = -dy / l * p[j + 2], ny = dx / l * p[j + 2];
      if (i) { const k = j - 4; this.vert(p[k] + ax, p[k + 1] + ay, 0, 1, c, p[k + 3], 0); this.vert(p[k] - ax, p[k + 1] - ay, 0, -1, c, p[k + 3], 0); this.vert(p[j] + nx, p[j + 1] + ny, 0, 1, c, p[j + 3], 0); this.vert(p[j] - nx, p[j + 1] - ny, 0, -1, c, p[j + 3], 0); }
      ax = nx; ay = ny;
    }
  }
  face(q, c, a, m = 1) { if (a <= .002 || !this.room(1)) return; this.vert(q[0], q[1], -1, -1, c, a, m); this.vert(q[2], q[3], 1, -1, c, a, m); this.vert(q[4], q[5], -1, 1, c, a, m); this.vert(q[6], q[7], 1, 1, c, a, m); }
  edge(x0, y0, x1, y1, w, c, a) { if (!this.room(1)) return; const l = Math.hypot(x1 - x0, y1 - y0) || 1, nx = -(y1 - y0) / l * w, ny = (x1 - x0) / l * w; this.vert(x0 + nx, y0 + ny, 0, 1, c, a, 3); this.vert(x0 - nx, y0 - ny, 0, -1, c, a, 3); this.vert(x1 + nx, y1 + ny, 0, 1, c, a, 3); this.vert(x1 - nx, y1 - ny, 0, -1, c, a, 3); }
  curtain(p, n, c) { if (!this.room(n)) return; for (let i = 1; i < n; i++) { const a = (i - 1) * 6, b = i * 6; this.vert(p[a], p[a + 1], p[a + 4], 0, c, p[a + 5], 2); this.vert(p[a + 2], p[a + 3], p[a + 4], 1, c, p[a + 5], 2); this.vert(p[b], p[b + 1], p[b + 4], 0, c, p[b + 5], 2); this.vert(p[b + 2], p[b + 3], p[b + 4], 1, c, p[b + 5], 2); } }
  end(f) {
    const gl = this.gl;
    const into = (p, map) => { gl.useProgram(p.p); gl.bindFramebuffer(gl.FRAMEBUFFER, map ? map.f : null); const w = map ? map.w : this.W, h = map ? map.h : this.H; gl.viewport(0, 0, w, h); gl.uniform2f(p.at('S'), w, h); };
    const tri = () => { gl.bindVertexArray(this.tri); gl.drawArrays(gl.TRIANGLES, 0, 3); }, tex = (p, n, u, t) => { gl.activeTexture(gl.TEXTURE0 + u); gl.bindTexture(gl.TEXTURE_2D, t); gl.uniform1i(p.at(n), u); };
    gl.disable(gl.BLEND); let p = this.pFloor; into(p, this.maps[0]); tex(p, 'H', 0, this.hist); gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, HIST, 6, gl.RED, gl.UNSIGNED_BYTE, f.hist);
    gl.uniform3fv(p.at('E'), cam.eye); gl.uniform3fv(p.at('R'), cam.r); gl.uniform3fv(p.at('U'), cam.u); gl.uniform3fv(p.at('F'), cam.f); gl.uniform3f(p.at('C'), cam.cx, cam.cy, cam.F);
    gl.uniform1f(p.at('T'), f.time); gl.uniform1f(p.at('M'), f.calm ? 0 : 1); gl.uniform1f(p.at('A'), f.energy); gl.uniform4fv(p.at('P'), f.spk); gl.uniform3fv(p.at('Q'), f.tint);
    gl.uniform1i(p.at('N'), f.count); gl.uniform4fv(p.at('O'), f.obj); gl.uniform3fv(p.at('K'), f.col); gl.uniform4fv(p.at('X'), f.shock); gl.uniform3fv(p.at('Y'), f.shockCol); tri();
    p = this.pBatch; gl.useProgram(p.p); gl.uniform2f(p.at('S'), this.W, this.H); gl.uniform1f(p.at('T'), f.calm ? 0 : f.time); gl.enable(gl.BLEND); gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_ALPHA);
    gl.bindVertexArray(this.vao); gl.bindBuffer(gl.ARRAY_BUFFER, this.vbo); gl.bufferSubData(gl.ARRAY_BUFFER, 0, this.v, 0, this.n); gl.drawElements(gl.TRIANGLES, this.n / 36 * 6, gl.UNSIGNED_SHORT, 0);
    gl.disable(gl.BLEND); p = this.pDown; for (let i = 1; i < this.maps.length; i++) { into(p, this.maps[i]); tex(p, 'I', 0, this.maps[i - 1].t); gl.uniform1f(p.at('A'), i === 1 ? 1 : 0); tri(); }
    gl.enable(gl.BLEND); gl.blendFunc(gl.ONE, gl.ONE); p = this.pUp; for (let i = this.maps.length - 1; i > 1; i--) { into(p, this.maps[i - 1]); tex(p, 'I', 0, this.maps[i].t); gl.uniform1f(p.at('A'), .85); tri(); }
    gl.disable(gl.BLEND); p = this.pFinal; into(p, null); tex(p, 'I', 0, this.maps[0].t); tex(p, 'B', 1, this.maps[1].t); gl.uniform1f(p.at('T'), f.calm ? 0 : f.time % 1); gl.uniform1f(p.at('A'), f.master); tri();
  }
}
class Flat {                               // plain canvas for PCs without WebGL 2: same scene, simpler light
  constructor(canvas) { this.canvas = canvas; this.g = canvas.getContext('2d', { alpha: false }); this.sprites = new Map(); }
  size(W, H) { this.W = this.canvas.width = W; this.H = this.canvas.height = H; }
  css(c, a) { return `rgba(${c.map(v => Math.round(255 * Math.min(1, v) ** (1 / 2.2))).join(',')},${clamp(a, 0, 1).toFixed(3)})`; }
  begin(f) {
    const g = this.g; g.globalCompositeOperation = 'source-over'; g.globalAlpha = 1; g.fillStyle = '#07080d'; g.fillRect(0, 0, this.W, this.H); g.globalCompositeOperation = 'lighter'; g.lineWidth = dprUsed;
    for (const r of [.5, 1, 1.5]) { g.beginPath(); for (let a = 0; a <= 360; a += 6) { const p = project(r * Math.sin(a * RAD), 0, r * Math.cos(a * RAD)); g.lineTo(p[0], p[1]); } g.strokeStyle = `rgba(120,150,210,${r === 1 ? .28 : .13})`; g.stroke(); }
    spk.forEach((s, i) => { const p = project(s.x, 0, s.z); this.glow(p[0], p[1], p[2] * .8, TINTS[i], lv[i] ** 2 * .6); });
  }
  sprite(c) {
    const k = this.css(c, 1); let s = this.sprites.get(k); if (s) return s;
    s = document.createElement('canvas'); s.width = s.height = 64; const x = s.getContext('2d'), q = x.createRadialGradient(32, 32, 0, 32, 32, 32); q.addColorStop(0, this.css(c, 1)); q.addColorStop(.35, this.css(c, .35)); q.addColorStop(1, this.css(c, 0)); x.fillStyle = q; x.fillRect(0, 0, 64, 64); this.sprites.set(k, s); return s;
  }
  glow(x, y, r, c, a) { if (a <= .01) return; this.g.globalAlpha = Math.min(1, a); this.g.drawImage(this.sprite(c), x - r, y - r, 2 * r, 2 * r); this.g.globalAlpha = 1; }
  ribbon(p, n, c) { const g = this.g; g.lineCap = 'round'; for (let i = 1; i < n; i++) { const j = i * 4; if (p[j + 3] < .01) continue; g.strokeStyle = this.css(c, p[j + 3] * .5); g.lineWidth = Math.max(1, p[j + 2]); g.beginPath(); g.moveTo(p[j - 4], p[j - 3]); g.lineTo(p[j], p[j + 1]); g.stroke(); } }
  face(q, c, a, m = 1) {
    if (m !== 1) { this.glow((q[0] + q[6]) / 2, (q[1] + q[7]) / 2, Math.abs(q[2] - q[0]) / 2 + 2, c, a); return; }
    const g = this.g; g.globalCompositeOperation = 'source-over'; g.fillStyle = this.css(c, a); g.beginPath(); g.moveTo(q[0], q[1]); g.lineTo(q[2], q[3]); g.lineTo(q[6], q[7]); g.lineTo(q[4], q[5]); g.fill(); g.globalCompositeOperation = 'lighter';
  }
  edge(x0, y0, x1, y1, w, c, a) { const g = this.g; g.strokeStyle = this.css(c, a); g.lineWidth = Math.max(1, w); g.beginPath(); g.moveTo(x0, y0); g.lineTo(x1, y1); g.stroke(); }
  curtain(p, n, c) {
    const g = this.g;
    for (let i = 1; i < n; i++) { const a = (i - 1) * 6, b = i * 6; g.fillStyle = this.css(c, p[b + 5] * .12); g.beginPath(); g.moveTo(p[a], p[a + 1]); g.lineTo(mix(p[a], p[a + 2], .4), mix(p[a + 1], p[a + 3], .4)); g.lineTo(mix(p[b], p[b + 2], .4), mix(p[b + 1], p[b + 3], .4)); g.lineTo(p[b], p[b + 1]); g.fill(); }
  }
  end(f) { const g = this.g; g.globalCompositeOperation = 'source-over'; g.fillStyle = `rgba(5,6,10,${clamp(1 - f.master, 0, 1).toFixed(3)})`; g.fillRect(0, 0, this.W, this.H); }
}

// ---------------------------------------------------------------------------------------------
// scene
// ---------------------------------------------------------------------------------------------
let show = null, gfx = null, phase = 'closed';       // closed | menu | starting | playing | stopping
let free = false, raf = 0, lastT = 0, quality = 1, dprUsed = 1;
const clock = { off: 0, set: false };                // demo time = page time + off
const lv = new Float32Array(6), want = new Float32Array(6), histF = new Uint8Array(HIST * 6);
const F = { time: 0, energy: 0, master: 0, calm: false, hist: histF, count: 0, spk: new Float32Array(24), tint: new Float32Array(TINTS.flat()), obj: new Float32Array(4 * FLOOR_OBJ), col: new Float32Array(3 * FLOOR_OBJ), shock: new Float32Array(4 * SHOCKS), shockCol: new Float32Array(3 * SHOCKS) };
const motes = Array.from({ length: 130 }, () => ({ x: Math.random() * 3.4 - 1.7, y: Math.random() * 1.1, z: Math.random() * 3.4 - 1.7, s: Math.random() * 6.3 }));
let sparks = [], lights = [], shocks = [], histT = 0, lean = [0, 0];
const buf = new Float32Array(4 * 64), cbuf = new Float32Array(6 * 80), ICE = lin('#9fe3ff');
const hand = { x: 0, z: 1, tx: 0, tz: 1, sel: 0, held: false, used: false, sent: 0, trail: [] };

function spark(x, y, z, n, c, v) {
  if (F.calm) return;
  for (let i = 0; i < n && sparks.length < 700; i++) { const a = Math.random() * 6.283, s = v * (.25 + Math.random()); sparks.push({ x, y, z, vx: Math.cos(a) * s, vy: v * (.2 + 1.1 * Math.random()), vz: Math.sin(a) * s, l: 0, m: .5 + Math.random() * 1.1, c }); }
}
const light = (x, y, z, c, a) => lights.push({ x, y, z, c, a });

function comet(o, t, b, dt, orb) {                  // a point of light with its path of the last second behind it
  const N = F.calm ? 8 : orb ? 20 : 40, step = F.calm ? .02 : .028, seg = poseAt(o.keys, t).seg; let n = 0;
  for (let i = 0; i < N; i++) {
    const at = t - i * step; if (at < o.start) break;
    const p = poseAt(o.keys, at); let cut = false; for (let k = p.seg; k < seg; k++) cut = cut || o.keys[k][1]; if (cut) break;      // it jumped here: no line across the room
    const g = bright(o, at, p.g), q = place(p.a, p.d, at * 2 + o.gain), s = project(q[0], q[1], q[2]), f = 1 - i / N;
    buf[n * 4] = s[0]; buf[n * 4 + 1] = s[1]; buf[n * 4 + 2] = s[2] * (orb ? .055 : .034) * (.25 + .75 * f) * (.5 + .7 * g); buf[n * 4 + 3] = (orb ? .5 : 1.15) * f * f * g; n++;
  }
  if (n > 1) gfx.ribbon(buf, n, o.rgb);
  const p = poseAt(o.keys, t), wide = p.w, q = place(p.a, p.d, t * 2 + o.gain), x = q[0], y = q[1], z = q[2], s = project(x, y, z);
  gfx.glow(s[0], s[1], s[2] * (orb ? .20 + .001 * wide : .15) * (.55 + .6 * b), o.rgb, (orb ? .55 : .8) * b); gfx.glow(s[0], s[1], s[2] * (orb ? .10 : .085), mixW(o.rgb, .55), 3.4 * b, true);
  light(x, y, z, o.rgb, b * (orb ? .9 : 1)); if (!orb && Math.random() < dt * 34 * b) spark(x, y, z, 1, o.rgb, .10);
  return [x, y, z];
}
function mist(o, t, b) {                            // a curtain of light over the arc the sound comes from
  const p = poseAt(o.keys, t), half = Math.max(14, p.w / 2 + 60 * (1 - Math.min(1, Math.abs(p.d)))), n = Math.min(72, Math.ceil(half / 3) + 2), hgt = .30 + .55 * b;
  for (let i = 0; i < n; i++) {
    const u = i / (n - 1) * 2 - 1, a = p.a + u * half, r = p.d * reach(a) * 1.06, x = r * Math.sin(a * RAD), z = r * Math.cos(a * RAD); let s = project(x, .01, z); cbuf[i * 6] = s[0]; cbuf[i * 6 + 1] = s[1];
    s = project(x * 1.03, hgt, z * 1.03); cbuf[i * 6 + 2] = s[0]; cbuf[i * 6 + 3] = s[1]; cbuf[i * 6 + 4] = a / 9; cbuf[i * 6 + 5] = 1.5 * b * b * (1 - u * u * u * u);
  }
  gfx.curtain(cbuf, n, o.rgb); const q = place(p.a, p.d * .97, 0); light(q[0], .25, q[2], o.rgb, b * .55); return [q[0], .3, q[2]];
}
function hits(o, t, dt) {                           // struck sounds: a burst of light and a wave over the floor
  for (const h of o.hits) {
    const age = t - h.t; if (age < 0 || age > 1.5) continue;
    const p = poseAt(o.keys, h.t + .01); let x = spk[3].x, z = spk[3].z; if (o.look !== 'wave') { const q = place(p.a, p.d * (p.w > 100 && p.d > .2 ? .55 : 1), 0); x = q[0]; z = q[2]; }
    const v = h.v * clamp(1 + (p.g + .5 * o.gain) / 24, .15, 1);
    if (o.look !== 'spark') shocks.push({ x, z, age, v: v * (o.look === 'wave' ? .7 : 1), c: o.rgb });
    if (o.look === 'wave') continue;
    const e = Math.exp(-age * (o.look === 'spark' ? 2.6 : 5)) * v * smooth(0, .025, age), s = project(x, .22, z);
    gfx.glow(s[0], s[1], s[2] * (.16 + .26 * v), o.rgb, 1.1 * e); gfx.glow(s[0], s[1], s[2] * (o.look === 'spark' ? .11 : .15), mixW(o.rgb, .5), 3.2 * e, true); light(x, .22, z, o.rgb, 1.5 * e);
    if (age < dt) spark(x, .25, z, Math.round(5 + 16 * v), o.rgb, .28 + .3 * v);
    if (o.look === 'spark' && !F.calm) for (let i = 0, a0 = null; i <= 40; i++) { const a = i / 40 * 6.2832, r = age * .32 + .03, s2 = project(x + r * Math.cos(a), .25, z + r * Math.sin(a)); if (a0) gfx.edge(a0[0], a0[1], s2[0], s2[1], dprUsed * 1.4, o.rgb, .5 * v * Math.exp(-age * 4)); a0 = [s2[0], s2[1]]; }
  }
}
const corner = Array.from({ length: 8 }, () => [0, 0, 0, 0, 0]);
const FACES = [[0, 1, 2, 3], [5, 4, 7, 6], [4, 0, 6, 2], [1, 5, 3, 7], [2, 3, 6, 7]], EDGES = [[0, 1], [2, 3], [0, 2], [1, 3]];      // front, back, sides, top
function cabinet(i) {
  const s = spk[i], [w, d, h, foot] = SIZE[i], l = lv[i], n = Math.max(.01, Math.hypot(s.x, s.z)), fx = -s.x / n, fz = -s.z / n, rx = fz, rz = -fx, c = TINTS[i];
  for (let k = 0; k < 8; k++) { const a = (k & 1 ? .5 : -.5) * w, y = foot + (k & 2 ? h : 0), b = (k & 4 ? -.5 : .5) * d, q = corner[k], X = s.x + rx * a + fx * b, Z = s.z + rz * a + fz * b, p = project(X, y, Z); q[0] = p[0]; q[1] = p[1]; q[2] = X; q[3] = y; q[4] = Z; }
  const mid = project(s.x, foot + h / 2, s.z); gfx.glow(mid[0], mid[1], mid[2] * (.24 + .34 * l), c, .10 + .75 * l * l);
  FACES.forEach((f, k) => {
    const q = f.map(j => corner[j]), m = [[fx, 0, fz], [-fx, 0, -fz], [-rx, 0, -rz], [rx, 0, rz], [0, 1, 0]][k];
    if (dot(m, (q[0][2] + q[3][2]) / 2 - cam.eye[0], (q[0][3] + q[3][3]) / 2 - cam.eye[1], (q[0][4] + q[3][4]) / 2 - cam.eye[2]) >= 0) return;
    const v = [.016, .008, .007, .007, .020][k] + (k === 0 ? .05 : .02) * l * l; gfx.face([q[0][0], q[0][1], q[1][0], q[1][1], q[2][0], q[2][1], q[3][0], q[3][1]], [v * (.5 + c[0]), v * (.5 + c[1]), v * (.6 + c[2])], .96);
    for (const [a, b] of EDGES) gfx.edge(q[a][0], q[a][1], q[b][0], q[b][1], dprUsed * (.9 + .5 * l), c, .22 + 1.5 * l * l);
    if (k) return;                                  // the drivers light up on the front
    const at = (u, up, r) => { const g = []; for (const [a, b] of [[-1, -1], [1, -1], [-1, 1], [1, 1]]) { const p = project(s.x + rx * (u + a * r) + fx * d * .51, foot + up * h + b * r, s.z + rz * (u + a * r) + fz * d * .51); g.push(p[0], p[1]); } gfx.face(g, mixW(c, .25), .12 + 2.6 * l * l, 0); };
    if (i === 2) { at(-.11, .5, .055); at(.11, .5, .055); at(0, .5, .03); } else if (i === 3) at(0, .5, .11); else { at(0, .30, .062); at(0, .60, .05); at(0, .84, .026); }
  });
}
// before the start: one quiet light circles the empty room
function attract() {
  if (F.calm) return; const a = F.time * 38;
  for (let i = 0; i < 44; i++) { const q = place(a - i * 1.7, 1, 0), s = project(q[0], q[1], q[2]), f = 1 - i / 44; buf.set([s[0], s[1], s[2] * .03 * (.3 + .7 * f), .55 * f * f], i * 4); }
  gfx.ribbon(buf, 44, ICE); const q = place(a, 1, 0), s = project(q[0], q[1], q[2]); gfx.glow(s[0], s[1], s[2] * .09, mixW(ICE, .5), 1.6, true); light(q[0], q[1], q[2], ICE, .5);
}
function yourTurn(t, dt) {
  for (let n = Math.min(36, Math.max(1, Math.round(dt * 60))), i = n - 1, k = 1 - Math.exp(-dt / n / .07); i >= 0; i--) {      // small steps, so the trail stays round when frames are slow
    if (!hand.used && !F.calm) { const a = (t - i * dt / n) * .9; hand.tx = .85 * Math.sin(a); hand.tz = .85 * Math.cos(a); }      // until it is touched it circles by itself
    hand.x += (hand.tx - hand.x) * k; hand.z += (hand.tz - hand.z) * k; hand.trail.unshift([hand.x, hand.z]);
  }
  if (!hand.used && !F.calm) send(false);
  const o = show.free[hand.sel], b = Math.max(.22, bright(o, t, 0)); hand.trail.length = Math.min(36, hand.trail.length);
  if (!F.calm) { hand.trail.forEach(([x, z], i) => { const s = project(x, .2, z), f = 1 - i / 36; buf.set([s[0], s[1], s[2] * .036 * (.3 + .7 * f), 1.1 * f * f * b], i * 4); }); gfx.ribbon(buf, hand.trail.length, o.rgb); }
  const s = project(hand.x, .2, hand.z); gfx.glow(s[0], s[1], s[2] * .20 * (.6 + .6 * b), o.rgb, b); gfx.glow(s[0], s[1], s[2] * .11, mixW(o.rgb, .55), 1 + 2.6 * b, true); light(hand.x, .2, hand.z, o.rgb, .3 + b); if (Math.random() < dt * 30 * b) spark(hand.x, .2, hand.z, 1, o.rgb, .12);
  if (performance.now() - hand.sent > 900) send(true);        // the engine stops this mode when the page goes quiet
}

function draw(now) {
  raf = requestAnimationFrame(draw);
  const real = (now - lastT) / 1000, dt = clamp(real, .001, .1); lastT = now; fit(real);
  const play = phase === 'playing' || phase === 'stopping', t = play && clock.set ? now / 1000 + clock.off + SEEN : -1, W = gfx.W, H = gfx.H; F.calm = calm.matches; F.time = (now / 1000) % 1000;
  // measured levels: quick to rise, slow to fall
  let sum = 0;
  for (let i = 0; i < 6; i++) { const w = play ? want[i] : 0; lv[i] += (w - lv[i]) * (1 - Math.exp(-dt / (w > lv[i] ? .045 : .24))); if (i !== 3) sum += lv[i]; F.spk.set([spk[i].x, spk[i].z, lv[i], SIZE[i][2] + SIZE[i][3]], i * 4); }
  for (histT += dt; histT > 1 / 60; histT -= 1 / 60) for (let i = 0; i < 6; i++) { histF.copyWithin(i * HIST + 1, i * HIST, i * HIST + HIST - 1); histF[i * HIST] = 255 * lv[i]; }
  const e = clamp(sum / 5 * 1.35, 0, 1); F.energy += (e - F.energy) * (1 - Math.exp(-dt / (e > F.energy ? 1.2 : 2.2))); F.master += ((play ? 1.35 / (1 + 1.1 * F.energy) : .55) - F.master) * (1 - Math.exp(-dt / (play ? .5 : .35)));
  // (the exposure follows the loudness like an eye: quiet lights shine, and the big moment keeps its colours)
  // camera: slow sway, leans towards an introduced speaker, rises when it gets loud
  let to = [0, 0]; if (play && show && !free) { const s = show.speakers.find(x => t >= x.from - .1 && t < x.to); if (s) to = [spk[s.ch].x * .16, spk[s.ch].z * .16]; }
  lean = lean.map((v, i) => v + ((F.calm ? 0 : to[i]) - v) * (1 - Math.exp(-dt / .7)));
  const tall = smooth(1.5, .6, W / H), yaw = F.calm || free ? 0 : 8 * Math.sin(F.time * .13) + 3 * Math.sin(F.time * .31), pitch = (free ? 47 : 27 + 13 * (F.calm ? .5 : F.energy)) + 16 * tall;
  aim(W, H, yaw * RAD, pitch * RAD, lean[0], lean[1], F.calm || free ? 1 : 1 + .05 * (1 - F.energy) * (play ? -1 : 1));

  lights = []; shocks = []; const names = []; gfx.begin(F);
  [0, 1, 2, 3, 4, 5].sort((a, b) => dot(cam.f, spk[b].x, 0, spk[b].z) - dot(cam.f, spk[a].x, 0, spk[a].z)).forEach(cabinet);
  if (play && show && t >= 0 && !free) for (const o of show.objects) {
    if (t < o.start || t > o.start + o.len + 1.5) continue;
    const b = bright(o, t, poseAt(o.keys, t).g); let at = null;
    if (o.hits.length) hits(o, t, dt);
    if (b > .01) {
      if (o.look === 'comet') at = comet(o, t, b, dt, false); else if (o.look === 'orb') at = comet(o, t, b, dt, true); else if (o.look === 'mist') at = mist(o, t, b);
      else if (o.look === 'drum') { const p = poseAt(o.keys, t), q = place(p.a, p.d * (p.w > 100 ? .55 : 1), 0); at = [q[0], .3, q[2]]; }
    }
    // a new instrument is named once, while it enters
    if (o.name && at && intro < 0 && !brandNow && t - o.start < 3 && b > .12 && !names.some(x => x.name === o.name)) names.push({ name: o.name, at, a: smooth(.1, .5, t - o.start) * smooth(3, 2.3, t - o.start) });
  }
  if (free && phase === 'playing') yourTurn(t, clamp(real, .001, .6)); else if (!play) attract();
  // floor lights and waves: the strongest ones
  lights.sort((a, b) => b.a - a.a); F.count = Math.min(FLOOR_OBJ, lights.length); for (let i = 0; i < F.count; i++) { const l = lights[i]; F.obj.set([l.x, l.y, l.z, l.a], i * 4); F.col.set(l.c, i * 3); }
  shocks.sort((a, b) => b.v * Math.exp(-2 * b.age) - a.v * Math.exp(-2 * a.age)); F.shock.fill(0); shocks.slice(0, SHOCKS).forEach((s, i) => { F.shock.set([s.x, s.z, s.age, s.v * (F.calm ? .35 : 1) * smooth(0, .06, s.age)], i * 4); F.shockCol.set(s.c, i * 3); });
  // sparks and dust
  sparks = sparks.filter(s => (s.l += dt) < s.m);
  for (const s of sparks) { const k = Math.exp(-dt * 1.8); s.vx *= k; s.vz *= k; s.vy = s.vy * k - dt * .10; s.x += s.vx * dt; s.y = Math.max(.01, s.y + s.vy * dt); s.z += s.vz * dt; const p = project(s.x, s.y, s.z), f = 1 - s.l / s.m; gfx.glow(p[0], p[1], p[2] * .013 + dprUsed * .8, s.c, 2.2 * f * f); }
  for (const m of motes) {
    if (!F.calm) { m.s += dt * .3; m.x += dt * .012 * Math.sin(m.s); m.y += dt * (.010 + .05 * lv[3]); m.z += dt * .012 * Math.cos(m.s * .7); if (m.y > 1.1) m.y = 0; }
    const p = project(m.x, m.y, m.z); gfx.glow(p[0], p[1], p[2] * .006 + dprUsed * .9, [.55, .7, 1], (.10 + .55 * F.energy) * (.5 + .5 * Math.sin(m.s * 3)) * smooth(0, .15, m.y) * smooth(1.1, .8, m.y));
  }
  gfx.end(F); labels(names); captions(t); bars.forEach((b, i) => b.style.setProperty('transform', `scaleY(${lv[i].toFixed(3)})`));
}
function fit(dt) {
  // steady frames matter more than resolution: draw fewer pixels when the PC cannot keep up
  if (!document.hidden && dt < .25 && quality > .5 && pace.left) {
    pace.sum += dt; if (++pace.n >= 50) {
      const mean = pace.sum / pace.n; pace.n = pace.sum = 0;
      if (pace.was && mean > pace.was * .85) { quality = pace.old; pace.left = 0; }                        // did not help: something else limits the frames
      else if (mean > 1 / 45) { pace.was = mean; pace.old = quality; quality *= .75; } else pace.was = 0;
    }
  }
  const w = root.clientWidth, h = root.clientHeight, cap = Math.sqrt(3840 * 2160 / Math.max(1, w * h)); dprUsed = Math.min(devicePixelRatio || 1, 2, cap) * quality; const key = `${w}x${h}x${dprUsed}`;
  if (key !== sizeKey) { sizeKey = key; gfx.size(Math.max(2, Math.round(w * dprUsed)), Math.max(2, Math.round(h * dprUsed))); }
}
let sizeKey = ''; const pace = { n: 0, sum: 0, was: 0, old: 1, left: 1 };

// ---------------------------------------------------------------------------------------------
// text on top of the picture
// ---------------------------------------------------------------------------------------------
const tagEl = (cls, text) => { const e = el('div', cls, text); $('#demoTags').append(e); return e; };
const nameEls = NAMES.map((n, i) => { const e = tagEl('demo-spk', n); e.style.setProperty('--c', TINT[i]); return e; }), you = tagEl('demo-spk', 'You'), tagEls = Array.from({ length: 6 }, () => tagEl('demo-tag'));
const bars = CH.map((c, i) => { const w = el('div', 'demo-bar'), h = el('div', 'demo-bar-h'), b = el('i'); b.style.setProperty('background', TINT[i]); h.append(b); w.append(h, el('span', '', c.id)); $('#demoLevels').append(w); return b; });
const move = (e, x, y, a) => { e.style.setProperty('transform', `translate(${x.toFixed(1)}px, ${y.toFixed(1)}px) translate(-50%, 0)`); e.style.setProperty('opacity', a.toFixed(2)); };
let intro = -1, capNow = null, brandNow = null;
function labels(list) {
  const k = 1 / dprUsed;
  const at = spk.map((s, i) => { const p = project(s.x, 0, s.z); return { i, x: p[0] * k, y: p[1] * k + 10 + (i === 3 ? 10 : 0) }; }).sort((a, b) => a.y - b.y);
  at.forEach((q, n) => { for (let j = 0; j < n; j++) if (Math.abs(q.x - at[j].x) < 76 && Math.abs(q.y - at[j].y) < 17) q.y = at[j].y + 17; move(nameEls[q.i], q.x, q.y, brandNow ? .15 : intro === q.i ? 1 : .5 + .45 * lv[q.i]); });
  const p = project(0, 0, 0); move(you, p[0] * k, (p[1] + p[2] * .10) * k, brandNow ? 0 : .45);
  tagEls.forEach((e, i) => { const q = list[i]; if (!q) { e.style.setProperty('opacity', '0'); return; } if (e.textContent !== q.name) e.textContent = q.name; const s = project(q.at[0], q.at[1] + .12, q.at[2]); move(e, s[0] * k, s[1] * k - 22, q.a * .9); });
}
function captions(t) {
  const on = phase === 'playing' && show && !free && t >= 0, now = x => t >= x.from && t < x.to;
  const c = on ? show.speakers.find(now) || show.texts.find(x => !x.big && now(x)) || null : null, b = on ? show.texts.find(x => x.big && now(x)) || null : null;
  if (c !== capNow) {
    capNow = c; intro = c && c.ch != null ? c.ch : -1; nameEls.forEach((e, i) => e.classList.toggle('on', i === intro)); const cap = $('#demoCap');
    if (c) { cap.replaceChildren(el('strong', intro >= 0 ? 'name' : '', intro >= 0 ? NAMES[intro] : c.line)); if (c.sub) cap.append(el('span', '', c.sub)); cap.style.setProperty('--c', intro >= 0 ? TINT[intro] : '#fff'); }
    cap.classList.toggle('show', !!c);
  }
  if (b !== brandNow) { brandNow = b; if (b) { $('#demoBrand strong').textContent = b.line; $('#demoBrand span').textContent = b.sub; } $('#demoBrand').classList.toggle('show', !!b); }
  $('#demoProg').style.setProperty('transform', `scaleX(${on ? clamp(t / show.length, 0, 1).toFixed(4) : 0})`);
}

// ---------------------------------------------------------------------------------------------
// start, stop, messages from the engine
// ---------------------------------------------------------------------------------------------
let run = 0, prevRun = 0, heard = 0, userStop = false, lastMsg = 0, loading = 0, ownFull = false, back = null, sendTimer = 0, wakeTimer = 0;
async function post(op, params = {}) {              // empty = done, otherwise what went wrong
  try {
    const r = await fetch(`/api/cmd?t=${encodeURIComponent(token)}`, { method: 'POST', headers: { 'Content-Type': 'application/x-www-form-urlencoded' }, body: new URLSearchParams({ op, ...params }) });
    if (r.ok) return ''; const d = await r.json().catch(() => ({})); return d.error || 'The app refused the command.';
  } catch { return 'BetterAudioForWindows is not responding.'; }
}
function say(msg) { $('#demoMsg').textContent = msg || ''; $('#demoMsg').hidden = !msg; }
function enter(p) {
  phase = p; root.dataset.phase = p; root.dataset.free = String(free); $('#demoStop').textContent = p === 'menu' ? 'Close' : 'Stop'; $('#demoStop').title = p === 'menu' ? 'Close (Esc)' : 'Stop (Esc)';
  $('#demoPanel').inert = p !== 'menu'; if (p === 'menu') hint();
}
function panel(done) {
  root.classList.toggle('done', done); $('#demoTitle').textContent = done ? 'That was your own room.' : 'Hear what your speakers can do';
  $('#demoLead').textContent = done ? 'Every sound was placed and mixed live while you listened. Now move one yourself.' : 'Forty seconds of music, not as a video: the app places every sound live, for the speakers in your room.';
  $('#demoStart span').textContent = done ? 'Play again' : 'Start the demo'; $('#demoStart').classList.toggle('primary', !done); $('#demoFreeStart').classList.toggle('primary', done);
}
function fallback() { const c = $('#demoCanvas'), n = c.cloneNode(false); c.replaceWith(n); gfx = new Flat(n); sizeKey = ''; fit(1); }
async function open() {
  if (phase !== 'closed') return;
  back = document.activeElement; root.hidden = false; $('.app').inert = true; document.documentElement.classList.add('demo-open'); free = false; layout(); say(''); panel(false); enter('menu');
  if (!gfx) { const c = $('#demoCanvas'); try { gfx = new Light(c); c.addEventListener('webglcontextlost', e => { e.preventDefault(); fallback(); }); } catch (err) { console.info('demo: plain canvas,', err.message); fallback(); } }
  lastT = performance.now(); if (!raf) raf = requestAnimationFrame(draw); $('#demoStop').focus({ preventScroll: true }); await load();
}
async function load() {
  const id = ++loading; $('#demoStart').disabled = $('#demoFreeStart').disabled = true;
  let d; try { const r = await fetch(`/api/demo?t=${encodeURIComponent(token)}`); d = r.ok ? await r.json() : { error: 'the app did not answer' }; } catch { d = { error: 'BetterAudioForWindows is not responding' }; }
  if (id !== loading) return; if (d.error) { show = null; say(`The demo cannot start: ${d.error}`); return; }
  show = prepare(d); $('#demoStart').disabled = false; $('#demoFreeStart').disabled = !show.free.length; $('#demoCredit').textContent = show.credit; $('#demoStart').focus({ preventScroll: true }); hand.sel = 0;
  $('#demoChips').replaceChildren(...show.free.map((o, i) => { const b = el('button', 'demo-chip', o.name); b.type = 'button'; b.style.setProperty('--c', o.color); b.setAttribute('aria-pressed', String(i === 0)); b.addEventListener('click', () => { hand.sel = i; $$('#demoChips button').forEach((x, k) => x.setAttribute('aria-pressed', String(k === i))); send(true); }); return b; }));
}
// what could spoil it: other sound, a low volume, too few speakers
function hint() {
  if (phase !== 'menu' || !state) return;
  const e = state.engine, apps = state.apps.filter(a => a.active).map(a => a.name), v = Math.round(e.vol * 100), list = [];
  list.push(apps.length ? `Pause other sound first. Playing now: ${apps.slice(0, 3).join(', ')}${apps.length > 3 ? ' and more' : ''}.` : 'Pause other sound first, so you hear only the demo.');
  if (!state.target) list.push('! No 5.1 output was found. Choose your speakers on the Setup page.'); else if (state.target.ch > 0 && state.target.ch < 6) list.push(`! This output has ${state.target.ch} channels, so Windows folds the surround sound together.`);
  list.push(e.mute ? '! Windows volume is muted.' : v < 15 ? `! Windows volume is only ${v} %. Turn it up a little: the start is quiet.` : `Windows volume is ${v} %. The start is quiet, later it gets loud.`);
  const key = list.join('|'), box = $('#demoHints'); if (box.dataset.key !== key) { box.dataset.key = key; box.replaceChildren(...list.map(s => el('li', s[0] === '!' ? 'bad' : '', s.replace(/^! /, '')))); }
  $('#demoUnmute').hidden = !e.mute;
}
async function start(asFree) {
  if (phase !== 'menu' || !show) return;
  if ($('#demoFull').checked && !document.fullscreenElement && root.requestFullscreen) root.requestFullscreen({ navigationUI: 'hide' }).then(() => { ownFull = true; }, () => {});
  prevRun = run; heard = 0; userStop = false; clock.set = false; free = asFree; sparks = []; lastMsg = performance.now(); say(''); layout();
  if (free) Object.assign(hand, { x: 0, z: .85, tx: 0, tz: .85, used: false, held: false, trail: [] });
  enter('starting'); $('#demoStop').focus({ preventScroll: true });
  const err = await post('demoStart', { free: asFree ? 1 : 0 }); if (err) { free = false; enter('menu'); say(err); }
}
function stop() { if (phase !== 'playing' && phase !== 'starting') return; userStop = true; enter('stopping'); post('demoStop'); }
function finished(why) {
  const whole = !free && show && heard > show.length - .7, was = free && root.classList.contains('done'); free = false; panel(whole || was); enter('menu');
  say(whole || userStop ? '' : why === 1 ? 'The output device changed, so the demo stopped.' : why === 2 ? 'Windows could not open the speakers. Try again.' : why || 'The demo was stopped.'); (whole ? $('#demoFreeStart') : $('#demoStart')).focus({ preventScroll: true });
}
function close() {
  if (phase !== 'menu') return; enter('closed'); root.hidden = true; $('.app').inert = false; document.documentElement.classList.remove('demo-open'); cancelAnimationFrame(raf); raf = 0; ownFull = false;
  if (document.fullscreenElement) document.exitFullscreen().catch(() => {}); if (back && back.focus) back.focus();
}
function onMessage(m) {
  const d = m.demo; if (!d) return; run = d.run; lastMsg = performance.now(); if (phase === 'closed') return;
  // A stereo output is measured after Windows folded the channels: then show what was sent to it. The
  // Windows volume is taken out again (up to 30 dB), so the lights also work when it is set low.
  const src = m.ch >= 6 ? m.rms : m.ours, up = clamp(-(d.vol || 0), 0, 30); for (let i = 0; i < 6; i++) want[i] = clamp((src[i] + up + 44) / 36, 0, 1) ** 1.15;
  if (phase === 'menu' || run === prevRun) return;
  if (d.st === 0) { finished(d.why); return; }
  if (d.t < 0) return;
  const s = d.t - performance.now() / 1000; clock.off = clock.set ? clock.off + (s - clock.off) * (s > clock.off ? .4 : .04) : s; clock.set = true; heard = d.t;      // the least delayed messages are the most accurate
  if (phase === 'starting') enter('playing');
}
setInterval(() => {
  if (phase === 'closed') return; hint();
  if (phase !== 'menu' && performance.now() - lastMsg > 2500) finished('The connection to the app was lost.');
}, 500);

// ---------------------------------------------------------------------------------------------
// "Your turn": the sound follows the mouse, a finger or the arrow keys
// ---------------------------------------------------------------------------------------------
function send(now) {
  if (!free || phase !== 'playing') return; const wait = 30 - (performance.now() - hand.sent);
  if (!now && wait > 0) { if (!sendTimer) sendTimer = setTimeout(() => { sendTimer = 0; send(true); }, wait); return; }
  hand.sent = performance.now(); const k = 1 / reach(Math.atan2(hand.tx, hand.tz) / RAD); post('demoMove', { x: (hand.tx * k).toFixed(3), y: (hand.tz * k).toFixed(3), sel: hand.sel });
}
function drag(e) { const r = root.getBoundingClientRect(), g = ground((e.clientX - r.left) * dprUsed, (e.clientY - r.top) * dprUsed), l = Math.max(1, Math.hypot(...g) / 1.25); hand.tx = g[0] / l; hand.tz = g[1] / l; hand.used = true; send(false); }
root.addEventListener('pointerdown', e => { if (!free || phase !== 'playing' || e.target.closest('button')) return; hand.held = true; root.setPointerCapture(e.pointerId); drag(e); e.preventDefault(); });
root.addEventListener('pointermove', e => { root.classList.add('wake'); clearTimeout(wakeTimer); wakeTimer = setTimeout(() => root.classList.remove('wake'), 1800); if (hand.held && free) drag(e); });
['pointerup', 'pointercancel', 'lostpointercapture'].forEach(n => root.addEventListener(n, () => { hand.held = false; }));
document.addEventListener('keydown', e => {
  if (phase === 'closed') return; const arrow = { ArrowLeft: [-1, 0], ArrowRight: [1, 0], ArrowUp: [0, 1], ArrowDown: [0, -1] }[e.key];
  if (e.key === 'Escape') { if (phase === 'menu') close(); else stop(); e.preventDefault(); }
  else if (free && phase === 'playing' && arrow) { hand.used = true; hand.tx = clamp(hand.tx + arrow[0] * .1, -1.25, 1.25); hand.tz = clamp(hand.tz + arrow[1] * .1, -1.25, 1.25); send(false); e.preventDefault(); }
  if (e.ctrlKey || e.key === 'Escape') e.stopPropagation();      // the dashboard's own shortcuts wait until the demo is closed
}, true);
document.addEventListener('fullscreenchange', () => { if (!document.fullscreenElement && ownFull) { ownFull = false; stop(); } });      // in full screen the page never sees Esc
document.addEventListener('visibilitychange', () => { if (document.hidden && free) stop(); });
addEventListener('pagehide', () => { if (phase === 'playing' || phase === 'starting') navigator.sendBeacon(`/api/cmd?t=${encodeURIComponent(token)}`, new URLSearchParams({ op: 'demoStop' })); });
$('#demoBtn').addEventListener('click', open); $('#demoStart').addEventListener('click', () => start(false)); $('#demoFreeStart').addEventListener('click', () => start(true));
$('#demoStop').addEventListener('click', () => { if (phase === 'menu') close(); else stop(); }); $('#demoUnmute').addEventListener('click', () => post('mute', { v: 0 }));
window.surroundDemo = { onMessage, get visible() { return phase !== 'closed'; }, get info() { return { phase, t: performance.now() / 1000 + clock.off, quality, renderer: gfx && gfx.constructor.name, levels: [...lv], energy: F.energy }; } };
})();
