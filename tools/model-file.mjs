import { open } from 'node:fs/promises';

async function readModelBytes(path) {
  const file = await open(path);
  try {
    const limit = 2 * 1_024 ** 2;
    const buffer = Buffer.allocUnsafe(limit + 1);
    let offset = 0;
    while (offset <= limit) {
      const { bytesRead } = await file.read(buffer, offset, buffer.length - offset, offset);
      if (!bytesRead) return buffer.subarray(0, offset);
      offset += bytesRead;
    }
    throw new Error('model file exceeds 2 MiB');
  } finally {
    await file.close();
  }
}

/** Use the same size bound and payload-free diagnostics in both model CLIs. */
export async function readModelFile(path) {
  const bytes = await readModelBytes(path);
  try {
    return JSON.parse(new TextDecoder('utf-8', { fatal: true }).decode(bytes));
  } catch {
    throw new Error('model must be a valid UTF-8 JSON file');
  }
}
