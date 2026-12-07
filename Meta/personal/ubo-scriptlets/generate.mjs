// Turns uBlock Origin's scriptlets into the resources that adblock-rust injects for `##+js(...)` filters, the way
// Brave does (brave-core-crx-packager, lib/adBlockRustUtils.js): each scriptlet's function source, with the names of
// the scriptlets it depends on. Scriptlets that uBO only lets its own lists use get permission bit 0, which Roqu gives
// to uBO's lists alone.
//
// This imports uBO's code, so only run it on a checkout of a uBO release:
//   git clone --depth 1 --branch <newest release tag> https://github.com/gorhill/uBlock <checkout>
//   node Meta/personal/ubo-scriptlets/generate.mjs <checkout> Base/res/ladybird/ubo-scriptlets.json

import { writeFileSync } from "node:fs";
import { resolve } from "node:path";
import { pathToFileURL } from "node:url";

const [checkout, output] = process.argv.slice(2);
if (!checkout || !output) {
    console.error("usage: generate.mjs <uBlock checkout> <output.json>");
    process.exit(1);
}

const { builtinScriptlets } = await import(pathToFileURL(resolve(checkout, "src/js/resources/scriptlets.js")).href);

const names = new Set(builtinScriptlets.map(scriptlet => scriptlet.name));
const resources = builtinScriptlets.map(scriptlet => {
    for (const dependency of scriptlet.dependencies ?? []) {
        if (!names.has(dependency)) throw new Error(`${scriptlet.name} depends on missing ${dependency}`);
    }
    const resource = {
        name: scriptlet.name,
        aliases: scriptlet.aliases ?? [],
        kind: { mime: "application/javascript" },
        content: Buffer.from(scriptlet.fn.toString()).toString("base64"),
        dependencies: scriptlet.dependencies ?? [],
    };
    if (scriptlet.requiresTrust) resource.permission = 1;
    return resource;
});

writeFileSync(output, JSON.stringify(resources));
console.log(`${resources.length} scriptlets, ${resources.filter(resource => resource.permission).length} trusted`);
