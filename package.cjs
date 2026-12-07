'use strict';

const assert = require('node:assert/strict');
const fs = require('node:fs/promises');
const path = require('node:path');
const {createHash} = require('node:crypto');
const [platform, nroPath, bundlePath, scratch, displayVersion] = process.argv.slice(2);
const archive = require(path.join(platform, 'core/archive.cjs'));
const tools = require(path.join(platform, 'engines/iz2s-core/tools/prepare-sd-app.cjs'));
const validator = require(path.join(platform, 'engines/iz2s-core/tools/nro-package.cjs'));
assert.equal(typeof validator.moduleCompanions, 'function', 'Use package tools from IZ2S 0.5.0 or later');
const id = 'nx2-brerun';
const programName = 'launcher.nro';
const programEntry = `switch/${programName}`;
const version = /^\d+\.\d+$/.test(displayVersion) ? `${displayVersion}.0` : displayVersion;
const rootNotices = ['LICENSE', 'THIRD_PARTY_NOTICES.md', 'THIRD_PARTY_LICENSES.txt'];

async function licenseFiles() {
  const paths = [...rootNotices];
  const switch1 = process.env.IZ_SWITCH1_SOURCE;
  for (const group of switch1 ? ['common', 'switch1'] : ['common']) {
    const folder = `licenses/${group}`;
    for (const name of (await fs.readdir(path.join(__dirname, folder))).sort())
      paths.push(`${folder}/${name}`);
  }
  const files = await Promise.all(paths.map(async name => ({name, bytes: await fs.readFile(path.join(__dirname, name))})));
  if (switch1) {
    files.push({name: 'LICENSE-NX-BreRun', bytes: await fs.readFile(path.join(switch1, 'LICENSE'))});
    files.push({name: 'LICENSE-SeedSwap', bytes: await fs.readFile(path.join(switch1, 'vendor/seedswap-dump/LICENSE'))});
  }
  return files;
}

async function saveModuleFiles() {
  const source = path.join(__dirname, 'standin');
  const binary = await fs.readFile(path.join(source, 'standin.nso'));
  const record = await fs.readFile(path.join(source, 'upstream.json'));
  const expected = JSON.parse(record).binary;
  assert(expected.path === 'standin.nso' && expected.bytes === binary.length && expected.sha256 === archive.sha(binary),
    'The save module differs from its upstream record');
  return [
    {name: 'standin.nso', bytes: binary},
    {name: 'standin-upstream.json', bytes: record},
    {name: 'LICENSE-standin', bytes: await fs.readFile(path.join(source, 'LICENSE'))},
    {name: 'SAVES.md', bytes: await fs.readFile(path.join(source, 'SAVES.md'))},
    {name: 'README-standin.md', bytes: await fs.readFile(path.join(source, 'README.md'))},
    {name: 'TEST-SD-SAVES.txt', bytes: await fs.readFile(path.join(__dirname, 'CONSOLE_TEST.txt'))},
  ];
}

async function main() {
  const nro = await fs.readFile(nroPath);
  const metadata = await validator.metadata(nro.length, (at, n) => nro.subarray(at, at + n));
  assert(validator.switch2Program(nro), 'expected a Switch 2 NRO');
  assert.equal(metadata.version, displayVersion);

  const licenses = await licenseFiles();
  const companions = [...await saveModuleFiles(), ...licenses];
  const companionEntries = companions.map(file => ({name: 'switch/' + file.name, bytes: file.bytes}));
  const app = {
    id, format: 'izlauncher.nro-app', abi: 1, target: 'switch2', program: programName,
    companions: companions.map(file => ({path: file.name, bytes: file.bytes.length, sha256: archive.sha(file.bytes)})),
  };
  const descriptor = {
    format: 'izlauncher.module', formatVersion: 1, apiVersion: 1, id, name: metadata.name,
    version, moduleVersion: version, author: 'IZ2S',
    platforms: ['linux-x64', 'linux-arm64'],
    requires: {platformApi: 1, shell: 'izlauncher', consoleAbi: 1},
    switch: {entry: 'switch/app.json', downloadName: id + '.iza', abi: 1,
      files: ['switch/app.json', programEntry, ...companionEntries.map(file => file.name)]},
    dependencies: [], settingsSchema: [], license: 'GPL-2.0-only',
  };

  const files = [
    {name: 'module.json', bytes: Buffer.from(JSON.stringify(descriptor))},
    {name: 'switch/app.json', bytes: Buffer.from(JSON.stringify(app))},
    {name: programEntry, bytes: nro},
    ...companionEntries,
    {name: 'README.md', bytes: await fs.readFile(path.join(__dirname, 'README.md'))},
    ...licenses.filter(file => rootNotices.includes(file.name)),
  ];
  const checksums = Object.fromEntries(files.map(file => [file.name, archive.sha(file.bytes)]));
  files.push({name: 'checksums.json', bytes: Buffer.from(JSON.stringify({algorithm: 'sha256', files: checksums}))});
  const bytes = archive.encode(files);
  await fs.writeFile(bundlePath, bytes);

  const imported = await tools.prepare(bundlePath, scratch);
  assert.equal(imported.format, '.nro');
  assert.equal(imported.id, id);
  assert.equal(imported.version, version);
  const installed = await fs.readFile(path.join(imported.folder, programName));
  assert(installed.equals(nro), 'the installed NRO differs from the standalone NRO');
  for (const {name, bytes} of companions) {
    const installedFile = await fs.readFile(path.join(imported.folder, name));
    assert(installedFile.equals(bytes), `The installed companion differs from ${name}`);
  }
  for (const file of [nroPath, bundlePath]) {
    const sum = createHash('sha256').update(await fs.readFile(file)).digest('hex');
    console.log(sum + '  ' + path.basename(file));
  }
}

main().catch(error => { console.error(error); process.exitCode = 1; });
