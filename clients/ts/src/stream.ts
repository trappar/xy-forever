// Streamed, replace-safe file writes (file.write_begin, file.write_data, file.write_end). The bytes
// go straight into a temporary file on the OP-XY; the device checks them, reads the file back and renames it onto the
// target in one step, so a cut cable or a power cut leaves the old file or the new one. No staging-size limit.
import { XyfError, isXyfError, statusError } from './errors.ts';
import { checkWaitMs, sha256 } from './client.ts';
import { afterJob, retryBusy } from './busy.ts';
import type { CallOptions, Client, TransferOptions } from './client.ts';
import * as v1 from './v1.ts';

/** Client.writeFile: the caller checked the path (checkChange) first. */
export async function writeStream(
  client: Client,
  path: string,
  data: Uint8Array,
  options: TransferOptions = {},
): Promise<{ written: number; readbackCrc: number; hashed: boolean }> {
  const crc = v1.crc32(data);
  const call = { signal: options.signal, timeoutMs: options.timeoutMs };
  const digest = await sha256(data);
  // busy at the start (a startup pick's save, a write window closing) is waited out, as for every file command
  const begin = () => client.call('file.write_begin', { path, size: data.length, crc, sha256: digest }, call);
  await afterJob(client, () => retryBusy(client, begin, call), call);
  await sendPieces(client, 'file.write_data', data, options);
  options.onCheck?.(); // file.write_end reads the file back before it answers
  const reply = await writeEnd(client, path, {
    signal: options.signal,
    timeoutMs: options.timeoutMs ?? checkWaitMs(data.length),
  });
  if (reply.written !== data.length || reply.readback_crc !== crc) {
    throw new XyfError(
      'crc',
      `file.write_end ${path}: ${reply.written} of ${data.length} bytes written, read-back CRC ` +
        `${reply.readback_crc.toString(16)}, expected ${crc.toString(16)}`,
      { command: 'file.write_end' },
    );
  }
  // 1.40: the read-back's SHA-256 too, which the device checked against the one sent: no file.hash after it
  const back = reply.readback_sha256 as Uint8Array | undefined;
  if (back && !(back.length === digest.length && back.every((byte, index) => byte === digest[index]))) {
    throw new XyfError('sha', `file.write_end ${path}: the read-back's SHA-256 differs`, {
      command: 'file.write_end',
    });
  }
  return { written: reply.written, readbackCrc: reply.readback_crc, hashed: back !== undefined };
}

/**
 * file.write_end, sent once more when no reply comes in call.timeoutMs (lost on the way, or a slow check). The OP-XY
 * reads the next request only once the check has ended, and answers a repeat of a write_end that succeeded with the
 * same reply (usb_menu_stream.cpp write_end, stream_done); after a failed one, the repeat is an error too. `busy`
 * while the write window then closes is waited out (retryBusy).
 */
async function writeEnd(client: Client, path: string, call: CallOptions & { timeoutMs: number }) {
  try {
    return await client.call('file.write_end', undefined, call);
  } catch (error) {
    if (!isXyfError(error, 'timeout')) throw error;
  }
  try {
    return await retryBusy(client, () => client.call('file.write_end', undefined, call), call);
  } catch (error) {
    if (!isXyfError(error, 'timeout', 'state', 'busy')) throw error; // aborted, disconnected, a check's own error
    const why = error.code === 'timeout' ? 'no answer' : error.message;
    throw new XyfError(
      error.code,
      `file.write_end ${path}: the OP-XY did not confirm its check of the file (asked twice, ` +
        `${Math.round(call.timeoutMs / 1000)} s each): ${why}`,
      { command: 'file.write_end', status: error.status, fields: error.fields, cause: error },
    );
  }
}

// A piece cut short on the way is dropped by the device (bad CRC), and the pieces after it in flight answer `range`.
// Resume at the first unconfirmed byte in smaller pieces, as reads do. The wait is past the device's
// partial-frame reset (IDLE_RESET_MS), so a resend is not swallowed by a cut frame, and far below its 5 s write limit.
const WRITE_RETRY_MS = v1.IDLE_RESET_MS + 100;
const WRITE_RESUMES = 4;
// After those the piece is still sent again this often until the timeout is over: its reply can be lost as well. A piece
// the device already has is answered at once, so a slow write needs no longer wait; below the 5 s write limit.
const WRITE_AGAIN_MS = 1_000;

/**
 * data in order through stage.data or file.write_data ({offset, data} -> {received}): from 1.33 (hello pipe) MAX_DATA
 * pieces with pipe of them in flight, else PUT_CHUNK pieces one at a time; onProgress after each. A pipelined write
 * that loses a piece (`range`) or stalls resumes at the first unconfirmed byte: one PUT_CHUNK piece alone, whose reply
 * says what the device has, then PUT_CHUNK pieces in flight. After WRITE_RESUMES tries without
 * progress the piece is sent every WRITE_AGAIN_MS until the timeout is over. A resend inside what the device has is ok and leaves it unchanged; file.write_end checks the file.
 */
export async function sendPieces(
  client: Client,
  name: 'stage.data' | 'file.write_data',
  data: Uint8Array,
  options: TransferOptions,
): Promise<void> {
  const depth = client.info.hello.pipe;
  let step = Math.min(depth > 1 ? v1.MAX_DATA : v1.PUT_CHUNK, client.info.limits.payload - 4);
  let done = 0;
  // received: the device's count after the piece ending at end. A pipelined reply can be ahead of it (a resend's, or
  // a lost reply's): the next piece starts at end, or (ahead) at received.
  const check = (received: number, end: number, ahead: boolean): void => {
    if (received < end || received > (depth > 1 ? data.length : end)) {
      throw new XyfError('protocol', `${name}: the device has ${received} bytes, expected ${end}`, { command: name });
    }
    done = ahead ? received : end;
    options.onProgress?.(done, data.length);
  };
  if (depth <= 1 || data.length === 0) {
    for (let at = 0; at < data.length; at += step) {
      const call = { signal: options.signal, timeoutMs: options.timeoutMs };
      const piece = data.subarray(at, at + step);
      check((await client.call(name, { offset: at, data: piece }, call)).received, at + piece.length, false);
    }
    return;
  }
  const command = v1.COMMANDS[name];
  const codec = v1.codecs[name];
  const timeout = options.timeoutMs ?? command.timeoutMs;
  const wait = Math.min(WRITE_RETRY_MS, timeout);
  const maxResumes = timeout > wait ? WRITE_RESUMES : 0;
  let stalled = 0;
  let left = timeout; // of the timeout, once the short retries are used up
  while (done < data.length) {
    let pipelined = false;
    try {
      if (stalled > 0) {
        const piece = data.subarray(done, done + step);
        const call = {
          signal: options.signal,
          timeoutMs: stalled === maxResumes ? Math.min(WRITE_AGAIN_MS, left) : wait,
        };
        check((await client.call(name, { offset: done, data: piece }, call)).received, done + piece.length, true);
        stalled = 0;
        left = timeout;
        continue;
      }
      pipelined = true;
      let sent = done,
        answered = done;
      await client.link.pipeline(command.type, {
        depth,
        timeoutMs: wait,
        resendMs: wait,
        signal: options.signal,
        next: () => {
          if (sent >= data.length) return null;
          const payload = codec.encodeRequest({ offset: sent, data: data.subarray(sent, sent + step) });
          sent = Math.min(sent + step, data.length);
          return payload;
        },
        reply: (payload) => {
          const decoded = codec.decodeReply(payload);
          if (!decoded.ok) throw statusError(command.name, decoded.status, decoded.fields);
          answered = Math.min(answered + step, data.length);
          check(decoded.fields.received, answered, false);
          return true;
        },
      });
    } catch (error) {
      const timedOut = isXyfError(error, 'timeout');
      if (!(timedOut || (pipelined && isXyfError(error, 'range')))) throw error;
      if (stalled === maxResumes) {
        left -= Math.min(WRITE_AGAIN_MS, left);
        if (left <= 0) throw error;
      } else stalled++;
      if (timedOut) await client.link.transport.pause?.(WRITE_RETRY_MS); // the simulator's clock; real time has passed
      step = Math.min(step, v1.PUT_CHUNK);
    }
  }
}
