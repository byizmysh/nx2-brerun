'use strict';

const assert = require('node:assert/strict');
const {execFileSync} = require('node:child_process');
const fs = require('node:fs/promises');
const path = require('node:path');
const [platform, nroPath, scratch, version] = process.argv.slice(2);
const archive = require(path.join(platform, 'core/archive.cjs'));
const tools = require(path.join(platform, 'engines/iz2s-core/tools/prepare-sd-app.cjs'));
const {inventory} = require(path.join(platform, 'engines/iz2s-core/tools/nro-package.cjs'));

async function main() {
  const output = path.join(scratch, 'nx2-brerun.iza');
  execFileSync(process.execPath, [path.join(__dirname, '../package.cjs'), platform, nroPath, output,
    path.join(scratch, 'verify'), version], {stdio: 'inherit'});
  const prepared = await tools.prepare(output, path.join(scratch, 'install'));
  const card = path.resolve(prepared.folder, '../../..');
  const onCard = name => path.join(card, name.slice('/sd/'.length));
  const io = {
    async list(dir) {
      return (await fs.readdir(onCard(dir), {withFileTypes: true})).map(entry => ({
        name: entry.name, type: entry.isDirectory() ? 'dir' : 'file',
      }));
    },
    async openRead(name) {
      const handle = await fs.open(onCard(name), 'r');
      return {handle, size: (await handle.stat()).size};
    },
    async read(file, offset, length) {
      const {buffer, bytesRead} = await file.handle.read(Buffer.alloc(length), 0, length, offset);
      assert.equal(bytesRead, length);
      return buffer;
    },
    close(file) { return file.handle.close(); },
  };
  const rows = await inventory(io);
  assert.equal(rows.length, 1);
  assert.equal(rows[0].displayPath, 'SD:/iz2s/modules/nx2-brerun/launcher.nro');
  assert.equal(rows[0].name, 'NX2 BreRun');
  assert.equal(rows[0].version, version);
  assert(rows[0].versionVerified);
  const module = await fs.readFile(path.join(prepared.folder, 'standin.nso'));
  assert(module.equals(await fs.readFile(path.join(__dirname, '../standin/standin.nso'))));

  const files = archive.decode(await fs.readFile(output));
  const original = files.find(file => file.name === 'switch/standin.nso');
  const checksums = files.find(file => file.name === 'checksums.json');
  const sums = JSON.parse(checksums.bytes);
  const descriptor = JSON.parse(files.find(file => file.name === 'module.json').bytes);
  assert.equal(descriptor.license, 'GPL-2.0-only');
  original.bytes[original.bytes.length - 1] ^= 1;
  sums.files[original.name] = archive.sha(original.bytes);
  checksums.bytes = Buffer.from(JSON.stringify(sums));
  const corrupt = path.join(scratch, 'corrupt.iza');
  await fs.writeFile(corrupt, archive.encode(files));
  await assert.rejects(tools.prepare(corrupt, path.join(scratch, 'invalid-install')), /companion checksum differs/);
  console.log('IZ2S 0.5.0 prepared and discovered the actual release IZA. Save module and licenses verified; changed companion rejected.');
}

main().catch(error => { console.error(error); process.exitCode = 1; });
