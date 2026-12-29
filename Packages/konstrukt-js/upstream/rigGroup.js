// Three.js clones userData, including the finished model's cache hints.
// Run once on the rig's own nodes, before a host can attach any children.
export function markRigDynamic(group) {
  group.userData.animated = true
  group.traverse(node => {
    delete node.userData.staticSubtree
    delete node.userData.staticShadow
    // Hosts may classify a whole branch or test each shadow caster directly.
    if (node === group || node.isMesh) node.userData.dynamicShadow = true
  })
}
