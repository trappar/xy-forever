import { describe, expect, it } from 'vitest';
import { changeRefusal, contentText, folderWritable, joinPath, nameProblem, parentOf, TOP } from '@/manage/model.ts';

describe('content state', () => {
  it('describes the content state', () => {
    expect(contentText(null, false)).toBe('Official content.');
    expect(contentText(null, true)).toMatch(/Needs repair/);
    expect(contentText(record({ state: 'installed', entry: 'lib3' }, [['a.svg', 'f'.repeat(64)]]), false)).toBe(
      'Content installed for lib3.',
    );
    expect(contentText(record({ state: 'switching', target: 'lib4' }), false)).toMatch(/lib4 did not finish/);
    expect(contentText(record({ state: 'official' }), false)).toBe('Official content.');
    expect(contentText('state=official\n', false)).toMatch(/Unknown content state/);
  });
});

/** content-state.json as the device writes it: the head line, then one file per line. */
function record(head: Record<string, string>, files: string[][] = []): string {
  const first = JSON.stringify({ schema: 'xy-forever.content-state', schema_version: 1, ...head }).slice(0, -1);
  const lines = files.map((f) => JSON.stringify(f));
  return `${first},"files":[\n${lines.join(',\n')}${lines.length ? '\n' : ''}]}\n`;
}

describe('path rules', () => {
  it('allows changes anywhere under /yaffs2 except bootloader.dev and upgrade/ (1.13)', () => {
    expect(changeRefusal('/yaffs2/content/a.wav')).toBeNull();
    expect(changeRefusal('/yaffs2/xy-forever/notes.txt')).toBeNull();
    expect(changeRefusal('/yaffs2/firmware.version')).toBeNull();
    expect(changeRefusal('/yaffs2/xy-forever/Bootloader.ldr')).toBeNull();
    expect(changeRefusal('/etc/passwd')).toMatch(/Only files under \/yaffs2\//);
    expect(changeRefusal('/yaffs2/content/../x')).toMatch(/not allowed/);
    expect(changeRefusal('/yaffs2/BootLoader.dev')).toMatch(/never changed by hand/);
    expect(changeRefusal('/yaffs2/upgrade/x.tfw')).toMatch(/never changed by hand/);
    expect(changeRefusal('/yaffs2/UPGRADE')).toMatch(/never changed by hand/);
    expect(changeRefusal('/yaffs2/xy-forever/wt/a/b/c/d/x.txt')).toBeNull(); // #124: 6 folders
    expect(changeRefusal('/yaffs2/xy-forever/wt/a/b/c/d/e/x.txt')).toMatch(/more than 6 folders/);
    expect(changeRefusal('/yaffs2/xy-forever/wt/a/b/c/d', true)).toBeNull();
    expect(changeRefusal('/yaffs2/xy-forever/wt/a/b/c/d/e', true)).toMatch(/more than 6 folders/);
  });
  it('knows which folders accept changes', () => {
    expect(folderWritable('/yaffs2')).toBe(true);
    expect(folderWritable('/yaffs2/content')).toBe(true);
    expect(folderWritable('/yaffs2/content/presets/')).toBe(true);
    expect(folderWritable('/yaffs2/upgrade')).toBe(false);
    expect(folderWritable('/yaffs2/upgrade/sub')).toBe(false);
    expect(folderWritable('/etc')).toBe(false);
  });
  it('joins and climbs paths, the two storages under TOP (#513)', () => {
    expect(joinPath('/yaffs2/content/', 'a')).toBe('/yaffs2/content/a');
    expect(joinPath(TOP, 'system')).toBe('/yaffs2');
    expect(joinPath(TOP, 'user')).toBe('/fat32');
    expect(parentOf('/yaffs2/content/a')).toBe('/yaffs2/content');
    expect(parentOf('/fat32/projects')).toBe('/fat32');
    expect(parentOf('/yaffs2')).toBe(TOP);
    expect(parentOf('/fat32/')).toBe(TOP);
    expect(parentOf(TOP)).toBe(TOP);
  });
  it('allows changes anywhere in /fat32, at any depth, never above the storages (#513)', () => {
    expect(changeRefusal('/fat32/projects/workspace.xy')).toBeNull();
    expect(changeRefusal('/fat32/upgrade/a/b/c/d/e/f/g/x.wav')).toBeNull();
    expect(changeRefusal('/fat32/a/../x')).toMatch(/not allowed/);
    expect(folderWritable('/fat32')).toBe(true);
    expect(folderWritable(TOP)).toBe(false);
  });
  it('checks typed names', () => {
    expect(nameProblem('ok.txt')).toBeNull();
    expect(nameProblem('a/b')).toMatch(/\//);
    expect(nameProblem(' ')).toMatch(/Type/);
  });
});
