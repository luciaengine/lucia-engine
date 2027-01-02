// A small, transport-independent registry. The native browser API and host
// applications both use the same allowlist and argument checks.
export function createToolRegistry(definitions) {
  const tools = new Map()
  for (const {
    name,
    description,
    properties = {},
    required = [],
    readOnly = false,
    run,
  } of definitions) {
    if (!/^[a-zA-Z0-9_-]+$/.test(name) || tools.has(name) || typeof run !== 'function')
      throw Error('Invalid or duplicate tool ' + name)
    const inputSchema = structuredClone({
      type: 'object',
      properties,
      required,
      additionalProperties: false,
    })
    tools.set(name, { run, description, inputSchema, annotations: { readOnlyHint: readOnly }, name })
  }
  function list() {
    return [...tools.values()].map(({ run, ...spec }) => structuredClone(spec))
  }
  async function call(name, args = {}, { signal } = {}) {
    signal?.throwIfAborted()
    const tool = tools.get(name)
    if (!tool) throw RangeError('Unknown tool ' + name)
    const { properties, required } = tool.inputSchema
    if (!args || typeof args !== 'object' || Array.isArray(args)) throw TypeError('Expected an object')
    for (const key of required) if (!Object.hasOwn(args, key)) throw TypeError('Missing ' + key)
    const clean = {}
    for (const [key, value] of Object.entries(args)) {
      if (!Object.hasOwn(properties, key)) throw TypeError('Unknown parameter ' + key)
      const rule = properties[key]
      const ok =
        rule.type === 'object'
          ? value !== null && typeof value === 'object' && !Array.isArray(value)
          : rule.type === 'integer'
            ? Number.isSafeInteger(value)
            : rule.type === 'number'
              ? Number.isFinite(value)
              : rule.type === 'array'
                ? Array.isArray(value) && value.length <= (rule.maxItems ?? Infinity)
                : (rule.type === 'boolean' || rule.type === 'string') && typeof value === rule.type
      if (
        !ok ||
        (rule.enum && !rule.enum.includes(value)) ||
        (typeof value === 'number' && (value < rule.minimum || value > rule.maximum)) ||
        (typeof value === 'string' &&
          (value.length > rule.maxLength || (rule.pattern && !new RegExp(rule.pattern).test(value))))
      )
        throw RangeError('Invalid ' + key)
      clean[key] = value
    }
    return structuredClone(await tool.run(clean, { signal }))
  }
  async function register(
    context = globalThis.document?.modelContext ?? globalThis.navigator?.modelContext,
  ) {
    if (typeof context?.registerTool !== 'function') return null
    const controller = new AbortController()
    const added = []
    const dispose = () => {
      if (controller.signal.aborted) return
      controller.abort()
      for (const name of added) context.unregisterTool?.(name)
    }
    try {
      for (const tool of list()) {
        await context.registerTool(
          {
            ...tool,
            execute: async (input, options) => {
              controller.signal.throwIfAborted()
              return JSON.stringify(await call(tool.name, input, options))
            },
          },
          { signal: controller.signal },
        )
        added.push(tool.name)
      }
      return dispose
    } catch (error) {
      dispose()
      throw error
    }
  }
  return Object.freeze({ list, call, register })
}
