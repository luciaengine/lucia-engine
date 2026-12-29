// Piles share a material batch. A second optional batch shows the gravel bed.

const clamp = (value, min, max) => Math.max(min, Math.min(max, value));

function hash01(value) {
  const x = Math.sin(value * 74.742 + 18.231) * 43758.5453;
  return x - Math.floor(x);
}

function buildGeometry(THREE, plan, { radialSegments = 12, record } = {}) {
  const positions = [], colors = [], uvs = [], indices = [];
  const segments = Math.max(8, Math.min(16, Math.round(radialSegments)));
  const addTriangle = (a, b, c, color, uvA = [0, 0], uvB = [0, 0], uvC = [0, 0]) => {
    const start = positions.length / 3;
    for (const point of [a, b, c]) positions.push(point.x, point.y, point.z);
    for (let i = 0; i < 3; i += 1) colors.push(color.r, color.g, color.b);
    uvs.push(...uvA, ...uvB, ...uvC);
    indices.push(start, start + 1, start + 2);
  };
  const addQuad = (a, b, c, d, color, uv0, uv1, uv2, uv3) => {
    addTriangle(a, b, c, color, uv0, uv1, uv2);
    addTriangle(a, c, d, color, uv0, uv2, uv3);
  };

  for (const [index, post] of plan.palisades.entries()) {
    const vertexStart = positions.length;
    const triangleStart = indices.length / 3;
    const radius = post.diameterM / 2;
    const pointed = post.kopfForm === 'spitz';
    const chamfer = clamp(post.diameterM * .075, .005, .016);
    const headHeight = pointed ? clamp(post.diameterM * .78, .07, .19) : chamfer;
    const bodyTop = post.topY - headHeight;
    const rough = post.holzbild === 'rustikal' ? .085 : .012;
    const seed = plan.settings.seed * 13 + index * 19;
    const shade = .8 + hash01(seed) * .2;
    const color = new THREE.Color(shade, shade, shade);
    const end = color.clone().multiplyScalar(1.22);

    // Flat backs follow the path tangent. A roll border is a sawn half log,
    // a split pile has broad hewn facets and a full pile stays round.
    const half = post.querschnitt === 'halb';
    const profile = post.querschnitt === 'gespalten'
      ? [[1,0],[.76,.49],[.36,.71],[-.22,.77],[-.62,.63],[-1,.1],[-.7,-.33],[-.2,-.57],[.11,-.44],[.49,-.29]]
      : Array.from({ length: half ? Math.ceil(segments / 2) + 1 : segments }, (_, i) => {
        const angle = half ? Math.PI * i / Math.ceil(segments / 2) : 2 * Math.PI * i / segments;
        return [Math.cos(angle), Math.sin(angle)];
      });
    const [cx, cz] = profile.reduce(([a, b], [x, z]) => [a + x / profile.length, b + z / profile.length], [0, 0]);
    const { x: tx, z: tz } = post.tangent;
    const create = (x, z, y) => ({
      x: post.x + radius * (tx * x - tz * z),
      z: post.z + radius * (tz * x + tx * z), y
    });
    const bottomCenter = create(cx, cz, post.footY);
    const topCenter = create(cx, cz, post.topY);
    const points = profile.map(([x, z], i) => {
      // Taper the driven end so adjacent piles don't share a flat cut at grade.
      const lower = .95 + (hash01(seed * 29 + i * 7) - .5) * 2 * rough;
      const upper = 1 + (hash01(seed * 41 + i * 13) - .5) * 2 * rough;
      const cap = Math.max(.45, upper - chamfer / radius);
      return {
        foot: create(x * lower, z * lower, post.footY),
        neck: create(x * upper, z * upper, bodyTop),
        head: create(cx + (x - cx) * cap, cz + (z - cz) * cap, post.topY)
      };
    });
    const project = p => [p.x, p.z];
    let v = hash01(index * 17);
    for (let i = 0; i < points.length; i++) {
      const a = points[i], b = points[(i + 1) % points.length];
      const next = v + Math.hypot(b.foot.x - a.foot.x, b.foot.z - a.foot.z);
      const side = color.clone().multiplyScalar(.96 + hash01(seed * 47 + i) * .08);
      addQuad(a.foot, a.neck, b.neck, b.foot, side,
        [post.footY, v], [bodyTop, v], [bodyTop, next], [post.footY, next]);
      addTriangle(bottomCenter, a.foot, b.foot, color, project(bottomCenter), project(a.foot), project(b.foot));
      if (pointed) {
        addTriangle(a.neck, topCenter, b.neck, end,
          [bodyTop, v], [post.topY, (v + next) / 2], [bodyTop, next]);
      } else {
        addQuad(a.neck, a.head, b.head, b.neck, side,
          [bodyTop, v], [post.topY, v], [post.topY, next], [bodyTop, next]);
        addTriangle(topCenter, b.head, a.head, end, project(topCenter), project(b.head), project(a.head));
      }
      v = next;
    }
    record?.(post, positions, vertexStart, triangleStart, indices.length / 3 - triangleStart);
  }
  const geometry = new THREE.BufferGeometry();
  geometry.setAttribute('position', new THREE.Float32BufferAttribute(positions, 3));
  geometry.setAttribute('color', new THREE.Float32BufferAttribute(colors, 3));
  geometry.setAttribute('uv', new THREE.Float32BufferAttribute(uvs, 2));
  geometry.setIndex(indices);
  geometry.computeVertexNormals();
  geometry.computeBoundingBox();
  geometry.computeBoundingSphere();
  return geometry;
}

function buildFoundationGeometry(THREE, plan) {
  const positions = [], colors = [], uvs = [], indices = [];
  const gravel = new THREE.Color('#777467');
  const addTriangle = (a,b,c) => {
    const start=positions.length/3;
    for(const p of [a,b,c]) positions.push(p.x,p.y,p.z);
    for(let i=0;i<3;i+=1) colors.push(gravel.r,gravel.g,gravel.b);
    const axis = Math.abs(b.x - a.x) + Math.abs(c.x - a.x) > Math.abs(b.z - a.z) + Math.abs(c.z - a.z) ? 'x' : 'z';
    const vertical = (a.x === b.x && a.z === b.z) || (a.x === c.x && a.z === c.z) || (b.x === c.x && b.z === c.z);
    for (const p of [a, b, c]) uvs.push(vertical ? p[axis] : p.x, vertical ? p.y : p.z);
    indices.push(start,start+1,start+2);
  };
  const addQuad=(a,b,c,d)=>{addTriangle(a,b,c);addTriangle(a,c,d);};
  const posts=plan.palisades, closed=plan.closed, half=plan.foundation.widthM*.5;
  const sections=posts.map((post,index)=>{
    const previous=posts[closed?(index-1+posts.length)%posts.length:Math.max(0,index-1)];
    const next=posts[closed?(index+1)%posts.length:Math.min(posts.length-1,index+1)];
    const dx=next.x-previous.x,dz=next.z-previous.z,length=Math.hypot(dx,dz)||1;
    const nx=-dz/length,nz=dx/length,topY=post.groundY-.035,bottomY=post.drainageBottomY;
    return {
      lt:{x:post.x+nx*half,y:topY,z:post.z+nz*half},rt:{x:post.x-nx*half,y:topY,z:post.z-nz*half},
      lb:{x:post.x+nx*half,y:bottomY,z:post.z+nz*half},rb:{x:post.x-nx*half,y:bottomY,z:post.z-nz*half}
    };
  });
  const intervals=closed?sections.length:sections.length-1;
  for(let index=0;index<intervals;index+=1){
    const a=sections[index],b=sections[(index+1)%sections.length];
    addQuad(a.lt,b.lt,b.rt,a.rt); addQuad(a.lb,a.rb,b.rb,b.lb);
    addQuad(a.lt,a.lb,b.lb,b.lt); addQuad(a.rt,b.rt,b.rb,a.rb);
  }
  if(!closed){
    const a=sections[0],b=sections.at(-1); addQuad(a.lt,a.rt,a.rb,a.lb); addQuad(b.lt,b.lb,b.rb,b.rt);
  }
  const geometry=new THREE.BufferGeometry();
  geometry.setAttribute('position',new THREE.Float32BufferAttribute(positions,3));
  geometry.setAttribute('color',new THREE.Float32BufferAttribute(colors,3));
  geometry.setAttribute('uv',new THREE.Float32BufferAttribute(uvs,2));
  geometry.setIndex(indices); geometry.computeVertexNormals(); geometry.computeBoundingBox(); geometry.computeBoundingSphere();
  return geometry;
}

export function kompilierePalisadenreihe(THREE, plan, options = {}) {
  if (!plan?.palisades?.length) return { woodGeometry: null, foundationGeometry: null, metrics: { drawCalls: 0, bauteile: 0, vertices: 0, dreiecke: 0 } };
  const woodGeometry = buildGeometry(THREE, plan, options);
  const foundationGeometry = options.includeFoundation === true ? buildFoundationGeometry(THREE, plan) : null;
  const vertices = woodGeometry.attributes.position.count + (foundationGeometry?.attributes.position.count || 0);
  const triangles = woodGeometry.index.count / 3 + (foundationGeometry?.index.count || 0) / 3;
  return {
    woodGeometry,
    foundationGeometry,
    metrics: Object.freeze({
      drawCalls: foundationGeometry ? 2 : 1,
      bauteile: plan.palisades.length,
      vertices,
      dreiecke: triangles,
      radialSegments: options.radialSegments || 12,
      quality: foundationGeometry ? 'bauansicht' : 'produkt'
    })
  };
}
