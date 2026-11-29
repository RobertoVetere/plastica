// The robot cell: a UR5e arm (meshes: Universal Robots ur_description, BSD-3-Clause) driven by the joint
// positions that the 1 kHz control loop on QNX publishes. The kinematic chain follows the official
// ur5e default_kinematics.yaml and visual_parameters.yaml.
import * as THREE from "three";
import { ColladaLoader } from "three/examples/jsm/loaders/ColladaLoader.js";
import { RoomEnvironment } from "three/examples/jsm/environments/RoomEnvironment.js";
import { OrbitControls } from "three/examples/jsm/controls/OrbitControls.js";

const KIN = [ // joint origins (xyz, rpy) relative to the parent link, ROS convention
  { name: "shoulder", xyz: [0, 0, 0.1625], rpy: [0, 0, 0] },
  { name: "upper_arm", xyz: [0, 0, 0], rpy: [Math.PI / 2, 0, 0] },
  { name: "forearm", xyz: [-0.425, 0, 0], rpy: [0, 0, 0] },
  { name: "wrist_1", xyz: [-0.3922, 0, 0.1333], rpy: [0, 0, 0] },
  { name: "wrist_2", xyz: [0, -0.0997, 0], rpy: [Math.PI / 2, 0, 0] },
  { name: "wrist_3", xyz: [0, 0.0996, 0], rpy: [Math.PI / 2, Math.PI, Math.PI] },
];
const VIS = { // mesh file, visual offset (xyz, rpy)
  base: ["base", [0, 0, 0], [0, 0, Math.PI]],
  shoulder: ["shoulder", [0, 0, 0], [0, 0, Math.PI]],
  upper_arm: ["upperarm", [0, 0, 0.138], [Math.PI / 2, 0, -Math.PI / 2]],
  forearm: ["forearm", [0, 0, 0.007], [Math.PI / 2, 0, -Math.PI / 2]],
  wrist_1: ["wrist1", [0, 0, -0.127], [Math.PI / 2, 0, 0]],
  wrist_2: ["wrist2", [0, 0, -0.0997], [0, 0, 0]],
  wrist_3: ["wrist3", [0, -0.0005, -0.0989], [Math.PI / 2, 0, 0]],
};
const HOME = [0.3, -1.75, 1.6, -1.45, -1.57, 0];
const GAIN = [0.9, 0.35, 0.45, 0.5, 0.4, 0.8];

function rpy(o, [r, p, y]) { o.rotation.set(r, p, y, "ZYX"); }

export function createCell(el) {
  const renderer = new THREE.WebGLRenderer({ antialias: true, alpha: true });
  renderer.setPixelRatio(Math.min(2, window.devicePixelRatio));
  renderer.shadowMap.enabled = true;
  renderer.shadowMap.type = THREE.PCFSoftShadowMap;
  renderer.toneMapping = THREE.ACESFilmicToneMapping;
  renderer.toneMappingExposure = 1.05;
  el.appendChild(renderer.domElement);
  const scene = new THREE.Scene();
  const pmrem = new THREE.PMREMGenerator(renderer);
  scene.environment = pmrem.fromScene(new RoomEnvironment(), 0.04).texture;
  const camera = new THREE.PerspectiveCamera(36, 1, 0.05, 50);
  camera.position.set(1.55, 1.05, 1.6);
  const controls = new OrbitControls(camera, renderer.domElement);
  controls.target.set(0, 0.42, 0);
  controls.enableDamping = true;
  controls.autoRotate = true;
  controls.autoRotateSpeed = 0.35;
  controls.minDistance = 1.0;
  controls.maxDistance = 4.0;

  const key = new THREE.DirectionalLight(0xffffff, 2.2);
  key.position.set(2.5, 4, 2);
  key.castShadow = true;
  key.shadow.mapSize.set(2048, 2048);
  key.shadow.camera.left = key.shadow.camera.bottom = -1.5;
  key.shadow.camera.right = key.shadow.camera.top = 1.5;
  key.shadow.bias = -0.0004;
  scene.add(key, new THREE.HemisphereLight(0xbfd6ff, 0x101318, 0.55));

  // floor: dark plinth with a soft grid
  const floor = new THREE.Mesh(new THREE.CircleGeometry(2.2, 96), new THREE.MeshStandardMaterial({ color: 0x14191f, roughness: 0.92, metalness: 0.05 }));
  floor.rotation.x = -Math.PI / 2;
  floor.receiveShadow = true;
  scene.add(floor);
  const grid = new THREE.PolarGridHelper(2.2, 24, 10, 96, 0x24303d, 0x1b232d);
  grid.position.y = 0.001;
  scene.add(grid);

  // robot root: ROS is Z-up, three.js is Y-up
  const root = new THREE.Group();
  root.rotation.x = -Math.PI / 2;
  scene.add(root);
  const links = { base: new THREE.Group() };
  root.add(links.base);
  const joints = [];
  let parent = links.base;
  for (const k of KIN) {
    const origin = new THREE.Group();
    origin.position.fromArray(k.xyz);
    rpy(origin, k.rpy);
    const joint = new THREE.Group(); // rotates about its local Z
    origin.add(joint);
    parent.add(origin);
    links[k.name] = joint;
    joints.push(joint);
    parent = joint;
  }

  // status ring around the monitored bearing (elbow = forearm joint)
  const ringMat = new THREE.MeshBasicMaterial({ color: 0x3ddc97, transparent: true, opacity: 0.9 });
  const ring = new THREE.Mesh(new THREE.TorusGeometry(0.085, 0.006, 16, 96), ringMat);
  const halo = new THREE.Mesh(new THREE.TorusGeometry(0.085, 0.022, 16, 96), new THREE.MeshBasicMaterial({ color: 0x3ddc97, transparent: true, opacity: 0.18, depthWrite: false }));
  ring.position.z = 0.0;
  links.forearm.add(ring, halo);

  const loader = new ColladaLoader();
  for (const [link, [file, xyz, r]] of Object.entries(VIS)) {
    loader.load(`/robot/${file}.dae`, (dae) => {
      const m = dae.scene;
      m.rotation.set(0, 0, 0);
      m.quaternion.identity();
      const holder = new THREE.Group();
      holder.position.fromArray(xyz);
      rpy(holder, r);
      m.traverse((o) => {
        if (o.isMesh) {
          o.castShadow = o.receiveShadow = true;
          const mats = Array.isArray(o.material) ? o.material : [o.material];
          o.material = mats.map((mt) => {
            const c = mt.color ? mt.color.clone() : new THREE.Color(0xcccccc);
            const lum = c.r * 0.3 + c.g * 0.59 + c.b * 0.11;
            const blue = c.b > c.r * 1.3;
            return new THREE.MeshPhysicalMaterial({ color: blue ? 0x2f6fd6 : lum < 0.2 ? 0x22262c : 0xd7dbe0,
              metalness: lum < 0.2 ? 0.2 : 0.35, roughness: blue ? 0.35 : 0.42, clearcoat: 0.6, clearcoatRoughness: 0.35 });
          });
          if (o.material.length === 1) o.material = o.material[0];
        }
      });
      holder.add(m);
      links[link].add(holder);
    });
  }

  let q = HOME.slice(), target = HOME.slice(), pulse = 0, color = new THREE.Color(0x3ddc97), want = new THREE.Color(0x3ddc97);
  function resize() {
    const w = el.clientWidth, h = el.clientHeight;
    renderer.setSize(w, h, false);
    renderer.domElement.style.width = w + "px";
    renderer.domElement.style.height = h + "px";
    camera.aspect = w / Math.max(1, h);
    camera.updateProjectionMatrix();
  }
  new ResizeObserver(resize).observe(el);
  resize();
  const clock = new THREE.Clock();
  (function loop() {
    const dt = Math.min(0.05, clock.getDelta());
    for (let i = 0; i < 6; i++) { q[i] += (target[i] - q[i]) * Math.min(1, dt * 12); joints[i].rotation.z = q[i]; }
    pulse += dt;
    color.lerp(want, Math.min(1, dt * 6));
    ringMat.color.copy(color);
    halo.material.color.copy(color);
    halo.material.opacity = 0.12 + 0.1 * (0.5 + 0.5 * Math.sin(pulse * 5));
    ring.rotation.z += dt * 0.6;
    controls.update();
    renderer.render(scene, camera);
    requestAnimationFrame(loop);
  })();
  return {
    setJoints(pos) { for (let i = 0; i < 6; i++) target[i] = HOME[i] + GAIN[i] * (pos[i] || 0); },
    setStatus(hex) { want.set(hex); },
  };
}
