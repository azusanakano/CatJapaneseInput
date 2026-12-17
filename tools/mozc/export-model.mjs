import { writeFile } from 'node:fs/promises';
import { pathToFileURL } from 'node:url';

import { decodeModel } from '../../lib/model.mjs';
import { readModelFile } from '../model-file.mjs';

const fixedHeaderSize = 88;

/** Converts a validated UTF-8 JSON model to the fixed-size native INT8 format. */
export function exportNativeModel(data) {
  const model = decodeModel(data, { dictionarySha256: data?.dictionarySha256 });
  const parameters = Object.values(model.parameters);
  const header = Buffer.alloc(fixedHeaderSize + parameters.length * 8);
  header.write('CATJINT8', 0, 'ascii');
  header.writeUInt32LE(model.version, 8);
  header.writeUInt32LE(0x00110000, 12); // Unicode 17.0.0
  header.write(model.dictionarySha256, 16, 'ascii');
  header[80] = (model.trainedModes.has('conversion') ? 1 : 0) |
    (model.trainedModes.has('prediction') ? 2 : 0);
  const weights = parameters.map(({ scale, values }, index) => {
    header.writeDoubleLE(scale, fixedHeaderSize + index * 8);
    return Buffer.from(values.buffer, values.byteOffset, values.byteLength);
  });
  return Buffer.concat([header, ...weights]);
}

async function main(args) {
  if (args.length !== 2) throw new Error('Usage: node tools/mozc/export-model.mjs <model.json> <model.bin>');
  const [input, output] = args;
  const data = await readModelFile(input);
  await writeFile(output, exportNativeModel(data), { flag: 'wx' });
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
  main(process.argv.slice(2)).catch(error => {
    console.error(error.message);
    process.exitCode = 1;
  });
}
