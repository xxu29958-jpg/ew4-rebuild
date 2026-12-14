'use strict';
// One local stdio tool. Guest JS runs inside QuickJS WebAssembly, never in Node.
const fs = require('node:fs');
const path = require('node:path');
const readline = require('node:readline');
const {newQuickJSWASMModuleFromVariant, shouldInterruptAfterDeadline} =
    require('quickjs-emscripten-core');
const variant = require('@jitl/quickjs-wasmfile-release-sync').default;
const notebook = path.resolve(process.argv[2], 'notebook.json');
const TOOL = {
  name: 'compute',
  description: 'Compute with synchronous JavaScript in QuickJS. Supply a function body with an explicit return of a small JSON value. Use files["note.txt"] to save, read or delete string notes across calls in this one research run. No host, network, shell, modules or console. Convert BigInt to string. Limit 2 seconds.',
  inputSchema: {
    type: 'object', properties: {code: {type: 'string'}},
    required: ['code'], additionalProperties: false,
  },
};
let calls = 0;
let engine;
async function compute(code) {
  if (++calls > 12 || typeof code !== 'string' || code.length > 12288) throw Error();
  engine ??= await newQuickJSWASMModuleFromVariant(variant);
  // Only JSON crosses the WebAssembly boundary. Paths supplied by the guest
  // are never resolved on the host, even if the guest rewrites the envelope.
  const notes = fs.existsSync(notebook) ? fs.readFileSync(notebook, 'utf8') : '{}';
  const program = '"use strict";const files=JSON.parse(' + JSON.stringify(notes) +
    ');const answer=(function(){\n' + code + '\n})();JSON.stringify({answer, files})';
  const raw = engine.evalCode(program, {
    memoryLimitBytes: 16 * 1024 * 1024,
    maxStackSizeBytes: 512 * 1024,
    shouldInterrupt: shouldInterruptAfterDeadline(Date.now() + 2000),
  });
  if (typeof raw !== 'string' || raw.length > 50000) throw Error();
  const {answer, files} = JSON.parse(raw);
  if (!files || typeof files !== 'object' || Array.isArray(files) ||
      Object.keys(files).length > 24 ||
      !Object.entries(files).every(([k,v]) =>
        /^[a-z0-9][a-z0-9_-]{0,47}\.(txt|md|js|json)$/i.test(k) && typeof v === 'string'))
    throw Error();
  const text = JSON.stringify(answer);
  if (!text || text.length > 8000 || JSON.stringify(files).length > 32000) throw Error();
  fs.writeFileSync(notebook, JSON.stringify(files), 'utf8');
  return text;
}

async function handle(message) {
  const {id, method, params} = message;
  if (id === undefined) return; // Notifications have no reply.
  const packet = {jsonrpc: '2.0', id};
  switch (method) {
    case 'initialize':
      packet.result = {protocolVersion: '2025-06-18', capabilities: {tools: {}},
        serverInfo: {name: 'mathlab', version: '1.0.0'}};
      break;
    case 'ping': packet.result = {}; break;
    case 'tools/list': packet.result = {tools: [TOOL]}; break;
    case 'tools/call':
      try {
        if (params.name !== TOOL.name) throw Error();
        const text = await compute(params.arguments.code);
        packet.result = {content: [{type: 'text', text}]};
      } catch {
        packet.result = {isError: true, content: [{type: 'text',
          text: 'Invalid calculation or resource limit. Return a small JSON value, use valid note names and reduce the search.'}]};
      }
      break;
    default: packet.error = {code: -32601, message: 'Unsupported method'};
  }
  process.stdout.write(JSON.stringify(packet) + '\n');
}

(async () => {
  for await (const line of readline.createInterface({input: process.stdin, crlfDelay: Infinity})) {
    if (line.length > 65536) throw Error();
    await handle(JSON.parse(line));
  }
})().catch(() => { process.exitCode = 1; });
