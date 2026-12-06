/**
 * Registers the text loader with the module system.
 *
 * `--import` runs this file, and registering is what actually installs the hooks.
 * Passing the loader itself to --import does not work: Node resolves the file
 * format before the load hook runs, and an .html import fails with
 * ERR_UNKNOWN_FILE_EXTENSION before the hook is ever consulted.
 *
 * registerHooks rather than register: the latter is the worker-thread form and is
 * deprecated in Node 26, and it prints a deprecation warning that would otherwise
 * land in the output of every test run and read as a problem.
 *
 * See text-loader.mjs for why the loader exists at all.
 */

import { registerHooks } from 'node:module';
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';

const TEXT_EXTENSIONS = ['.html', '.txt', '.svg'];

registerHooks({
    load(url, context, nextLoad) {
        for (const extension of TEXT_EXTENSIONS) {
            if (!url.endsWith(extension)) continue;

            const source = readFileSync(fileURLToPath(url), 'utf8');

            return {
                format: 'module',
                shortCircuit: true,
                // The module default-exports the file contents as a string, which
                // is the shape Wrangler's Text rule produces.
                source: `export default ${JSON.stringify(source)};`
            };
        }

        return nextLoad(url, context);
    }
});
