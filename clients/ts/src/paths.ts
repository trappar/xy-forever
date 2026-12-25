// Where XY Forever keeps its files on the OP-XY (/yaffs2): the one place these paths are written.
/** XY Forever's folder on the OP-XY's system storage. */
export const XYF_ROOT = '/yaffs2/xy-forever';
/** Open-XY's own folder: the mods its loader reads, and what it writes there. */
export const OPEN_XY_ROOT = '/yaffs2/open-xy';
/** Scratch folder for transfers. */
export const TMP_ROOT = `${XYF_ROOT}/tmp`;
/** The firmware library: one folder per entry. */
export const LIBRARY_ROOT = `${XYF_ROOT}/firmware`;
/** The installed content's record, and its previous copy while a switch runs. */
export const CONTENT_STATE = `${XYF_ROOT}/content-state.json`;
export const CONTENT_STATE_OLD = `${CONTENT_STATE}.old`;
