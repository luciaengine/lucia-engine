// Wake the host on source edits. Git remains authoritative for what changed.
// One recursive watch on macOS uses FSEvents, including new source directories.
import { watch } from 'node:fs';

const watcher = watch(process.argv[2], { recursive: true }, (_, name) => {
  if (name && /^(?:build|\.git)(?:\/|$)/.test(name)) return;
  if (!process.stdout.writableNeedDrain) process.stdout.write('!');
});
process.stdin.on('end', () => watcher.close());
process.stdin.resume();
process.stdout.write('+');
