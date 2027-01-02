#ifndef XYF_COLD_LAYOUT_HPP
#define XYF_COLD_LAYOUT_HPP
// Cold module + stack reservation (xyf_build.py layout()), the same in every build
// mode: a 544 KiB code window to 0x8ab88000, stack to 0x8ab8c000, below the stage-2 window (0x8ab90000). The whole range lies above
// the stock allocator arena and below A's job region, where no stock reference,
// stock allocation or outer LDR load exists (xyf_build.py check_memory_map;
// docs/architecture/boot.md, "Memory map").
// B's job region (the jobs run on B: usb_menu_job_slot.cpp): their state and work
// in 0x8b000000..0x8b800000, above the free gap, below the
// session scratch and staging. Nothing else may claim it: xyf_build.py check_memory_map checks these
// numbers against its JOB_REGION and every other reservation; cold.cpp's protected ranges keep any
// loaded image out of it.
#define XYF_JOB_REGION_BEGIN 0x8b000000u
#define XYF_JOB_REGION_END 0x8b800000u
// A's table of blobs (link/blob_table.hpp), in the free gap above the stage-2 window; nothing on B.
#define XYF_BLOB_TABLE_BEGIN 0x8ac00000u
#define XYF_BLOB_TABLE_END 0x8ac08000u
// The start without a restart (boot/hand_over.hpp): its stub, the stub's stack and its record, on both.
#define XYF_HAND_OVER_BEGIN 0x8ac08000u
#define XYF_HAND_OVER_END 0x8ac10000u
// B's read-ahead buffer (link/file_client.hpp stream_buffer). A and B each use its first 16 KiB for a stock copy.
#define XYF_READ_BUFFER_BEGIN 0x8ac10000u
#define XYF_READ_BUFFER_END 0x8ac20000u
// B's Mods page (menu/usb_menu_open_xy.cpp): the mods it read and the text it works on, above it; nothing on A.
#define XYF_MODS_LIST_BEGIN 0x8ac20000u
#define XYF_MODS_LIST_END 0x8ac40000u
// B's second framebuffer (ui/key_ui_present.ipp), above it; nothing on A.
#define XYF_SECOND_FRAME_BEGIN 0x8ac40000u
#define XYF_SECOND_FRAME_END 0x8ac7c000u
// The serial's bytes from the computer until B reads them (usb/mtp_usb.cpp; the USB interrupt writes them), with
// nothing beside it; nothing on A.
#define XYF_SERIAL_RING_BEGIN 0x8ac80000u
#define XYF_SERIAL_RING_END 0x8ac82000u
// The tutorial's practice tables (ui/tutorial.hpp Practice), above it; before them, ui/assets.ipp's work memory;
// nothing on A.
#define XYF_TUTORIAL_BEGIN 0x8ac90000u
#define XYF_TUTORIAL_END 0x8aca0000u
// B's Sound packs page (menu/usb_menu_pack_list.hpp PackTables), above it; nothing on A.
#define XYF_PACKS_BEGIN 0x8aca0000u
#define XYF_PACKS_END 0x8acc0000u
// B's MTP objects (native/mtp_responder.hpp Table): every entry of an open folder; nothing on A.
#define XYF_MTP_TABLE_BEGIN 0x8acc0000u
#define XYF_MTP_TABLE_END 0x8ad80000u
// Zero-initialized cold globals (native/boot_zero.hpp): cleared at cold entry before any service runs, on both.
#define XYF_BOOT_ZERO_BEGIN 0x8ad80000u
#define XYF_BOOT_ZERO_END 0x8ad90000u
// B's font and small shapes, unpacked (ui/assets.ipp); nothing on A.
#define XYF_UI_ASSETS_BEGIN 0x8ad90000u
#define XYF_UI_ASSETS_END 0x8ad98000u
#define XYF_STACK_END 0x8ab8c000u
// The stack watermark (file_boot, key_ui) paints from the module end, but no lower
// than 32 KiB below the stack top (the stack and 16 KiB under it, about what earlier builds painted), so a large code window costs no time.
#define XYF_STACK_PAINT_FLOOR (XYF_STACK_END - 0x8000u)
#endif
