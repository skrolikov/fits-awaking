export async function resolve(specifier, context, nextResolve) {
  if (specifier.startsWith('.') && !/\.(js|json|mjs|cjs|node|wasm)$/i.test(specifier)) {
    try {
      return await nextResolve(specifier + '.js', context);
    } catch (error) {
      if (error?.code !== 'ERR_MODULE_NOT_FOUND') throw error;
      return nextResolve(specifier + '.json', {
        ...context,
        importAttributes: { type: 'json' },
      });
    }
  }
  if (specifier.endsWith('.json')) {
    return nextResolve(specifier, {
      ...context,
      importAttributes: { type: 'json' },
    });
  }
  return nextResolve(specifier, context);
}

export async function load(url, context, nextLoad) {
  if (url.endsWith('.json')) {
    return nextLoad(url, {
      ...context,
      importAttributes: { type: 'json' },
    });
  }
  return nextLoad(url, context);
}
