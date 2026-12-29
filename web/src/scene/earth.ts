import {
  AdditiveBlending, BackSide, Group, Mesh, type Object3D, ShaderMaterial, SphereGeometry, SRGBColorSpace, type Texture,
  TextureLoader, Vector3,
} from 'three';

const POLAR_RADIUS = 1 - 1 / 298.257223563; // the Earth is slightly squashed

const surfaceVertex = /* glsl */ `
  varying vec2 vUv;
  varying vec3 vNormal;
  varying vec3 vView;
  void main() {
    vUv = uv;
    vNormal = normalize(mat3(modelMatrix) * normal);
    vec4 world = modelMatrix * vec4(position, 1.0);
    vView = cameraPosition - world.xyz;
    gl_Position = projectionMatrix * viewMatrix * world;
  }
`;

const surfaceFragment = /* glsl */ `
  uniform sampler2D day;
  uniform sampler2D night;
  uniform vec3 sun;
  varying vec2 vUv;
  varying vec3 vNormal;
  varying vec3 vView;
  void main() {
    vec3 n = normalize(vNormal);
    float sunHeight = dot(n, sun);
    float daylight = smoothstep(-0.12, 0.18, sunHeight);

    // Muted, so that the satellites stay the brightest thing on screen.
    vec3 ground = texture2D(day, vUv).rgb;
    float grey = dot(ground, vec3(0.3, 0.59, 0.11));
    ground = mix(vec3(grey), ground, 0.8) * (0.25 + 0.6 * max(sunHeight, 0.0));
    vec3 lights = pow(texture2D(night, vUv).rgb, vec3(1.3)) * 1.1;
    vec3 color = mix(lights + ground * 0.12, ground, daylight);

    float rim = pow(1.0 - max(dot(n, normalize(vView)), 0.0), 3.0);
    color += vec3(0.25, 0.45, 0.75) * rim * (0.12 + 0.5 * daylight);
    gl_FragColor = vec4(color, 1.0);
    #include <colorspace_fragment>
  }
`;

const airVertex = /* glsl */ `
  varying vec3 vNormal;
  varying vec3 vView;
  void main() {
    vec4 world = modelMatrix * vec4(position, 1.0);
    vNormal = normalize(mat3(modelMatrix) * normal);
    vView = normalize(cameraPosition - world.xyz);
    gl_Position = projectionMatrix * viewMatrix * world;
  }
`;

const airFragment = /* glsl */ `
  uniform vec3 sun;
  varying vec3 vNormal;
  varying vec3 vView;
  void main() {
    float edge = max(-dot(normalize(vNormal), normalize(vView)), 0.0);
    float light = smoothstep(-0.35, 0.5, dot(normalize(vNormal), sun));
    gl_FragColor = vec4(vec3(0.3, 0.55, 0.95) * pow(edge, 2.5) * 2.2 * light, 1.0);
  }
`;

/** The globe. Its radius is 1, and turning it is left to the caller. */
export class Earth {
  readonly group = new Group();
  private readonly spinning = new Group();
  private readonly sun = { value: new Vector3(1, 0, 0) };

  constructor(textures: { day: Texture; night: Texture }) {
    const surface = new Mesh(
      new SphereGeometry(1, 128, 64),
      new ShaderMaterial({
        vertexShader: surfaceVertex,
        fragmentShader: surfaceFragment,
        uniforms: { day: { value: textures.day }, night: { value: textures.night }, sun: this.sun },
      }),
    );
    surface.scale.y = POLAR_RADIUS;
    const air = new Mesh(
      new SphereGeometry(1.025, 96, 48),
      new ShaderMaterial({
        vertexShader: airVertex,
        fragmentShader: airFragment,
        uniforms: { sun: this.sun },
        side: BackSide,
        blending: AdditiveBlending,
        transparent: true,
        depthWrite: false,
      }),
    );
    this.spinning.add(surface);
    this.group.add(this.spinning, air);
  }

  static async load(anisotropy: number): Promise<Earth> {
    const loader = new TextureLoader();
    const load = async (name: string): Promise<Texture> => {
      const texture = await loader.loadAsync(new URL(`textures/${name}`, document.baseURI).href);
      texture.colorSpace = SRGBColorSpace;
      texture.anisotropy = anisotropy;
      return texture;
    };
    const [day, night] = await Promise.all([load('earth-day.jpg'), load('earth-night.jpg')]);
    return new Earth({ day, night });
  }

  /** Attaches something to the ground, so that it turns with the Earth. */
  attach(object: Object3D): void {
    this.spinning.add(object);
  }

  update(greenwichAngle: number, sun: Vector3): void {
    this.spinning.rotation.y = greenwichAngle;
    this.sun.value.copy(sun);
  }

  /** Converts a point fixed to the ground into scene coordinates. */
  groundToScene(point: Vector3): Vector3 {
    return point.applyAxisAngle(new Vector3(0, 1, 0), this.spinning.rotation.y);
  }
}
