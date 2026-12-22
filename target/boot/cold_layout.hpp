#ifndef XYF_COLD_LAYOUT_HPP
#define XYF_COLD_LAYOUT_HPP
// Cold module + stack reservation (xyf_build.py layout()). The wide product layout,
// every build mode's, specifies -DXYF_STACK_END=0x8ab84000u: a 512 KiB code window to 0x8ab80000, stack to
// 0x8ab84000, below the stage-2 window (0x8ab90000). The whole range lies above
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
// B's read-ahead buffer (link/file_client.hpp stream_buffer), above it; nothing on A.
#define XYF_READ_BUFFER_BEGIN 0x8ac10000u
#define XYF_READ_BUFFER_END 0x8ac20000u
#ifndef XYF_STACK_END
#define XYF_STACK_END 0x8ab10000u
#elif XYF_STACK_END == 0x8ab84000u
// The stack watermark (file_boot, key_ui) paints from the module end, but in the
// wide layout no lower than 32 KiB below the stack top (the stack and 16 KiB
// under it, about what earlier builds painted), so a large code window costs no time.
#define XYF_STACK_PAINT_FLOOR (XYF_STACK_END - 0x8000u)
#endif
#endif
