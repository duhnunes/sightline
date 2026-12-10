// Builds packaging/THIRD-PARTY-NOTICES.txt from the license files in
// third_party/, so the notices shipped with the DLL always match the
// libraries it is built with.
// Usage: node packaging/make-notices.mjs   (from the repository root)
import { readFileSync, writeFileSync } from 'node:fs'

const read = (p) => readFileSync(p, 'utf8').replace(/^﻿/, '').replace(/\r\n/g, '\n').trimEnd()

const parts = [
  // Headers only: Sightline uses the game's own ImGui through TSPE (tspe_ui.dll).
  ['Dear ImGui 1.91.9b', 'https://github.com/ocornut/imgui', 'third_party/imgui/LICENSE.txt'],
  ['TSPE SDK', 'https://tspe.duhnunes.dev', 'third_party/tspe_sdk/LICENSE.txt'],
]

const rule = '='.repeat(78)
let text =
  'THIRD-PARTY NOTICES\n\n' +
  'Sightline includes the following third-party components. Each is\n' +
  'distributed under its own license, reproduced in full below.\n'
for (const [name, url, file] of parts) text += `\n${rule}\n${name}\n${url}\n${rule}\n\n${read(file)}\n`

writeFileSync('packaging/THIRD-PARTY-NOTICES.txt', text.replace(/\n/g, '\r\n'))
console.log('wrote packaging/THIRD-PARTY-NOTICES.txt')
