// A borrowed, zero-copy view. No scene graph objects, textures or materials
// cross this boundary. Meshlet offsets are local to their part. Sawn and broken
// ends of the bark, where `joint` has a negative z, read the `cut` textures.
const textures = (maps) =>
  Object.fromEntries(
    Object.entries(maps).map(([key, { image }]) => [
      key,
      { data: image.data, width: image.width, height: image.height },
    ]),
  )
export function getForestBuffers(forest) {
  const models = forest.models.map((tree) => ({
    recipe: { ...tree.recipe },
    meshes: tree.children
      .filter((m) => m.geometry.index.count)
      .map(({ name, geometry, material }) => ({
        name: tree.recipe.asset === 'rock' ? 'stone' : name,
        alphaTest: material.alphaTest,
        opacity: material.opacity,
        attributes: Object.fromEntries(
          Object.entries(geometry.attributes).map(([key, a]) => [
            key,
            { data: a.array, itemSize: a.itemSize, normalized: a.normalized },
          ]),
        ),
        index: geometry.index.array,
        meshlets: geometry.meshlets,
        textures: textures(tree.maps[name]),
        ...(name === 'bark' && tree.maps.cut && { cut: textures(tree.maps.cut) }),
      })),
  }))
  const batches = forest.batches.map(({ model, matrices, colours }) => ({ model, matrices, colours }))
  return { models, batches }
}
