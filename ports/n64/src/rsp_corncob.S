############################################################
# rsp_corncob.S
#
# The game's own RSP commands, beside rdpq's: a flat, depth-tested polygon as a fan of triangles from its first corner,
# up to ten corners to a command, where rdpq takes each triangle's three corners in commands of their own; and the
# primitive colour, so that a polygon's colour and its triangles take no change of overlay between them, but for the
# first triangle after a change of mode, which goes through rdpq. The RSP sets each triangle up as rdpq's TRIANGLE
# command does, with libdragon's own routine.
############################################################
#include <rsp_queue.inc>
#include <rdpq_macros.h>

    .data

    RSPQ_BeginOverlayHeader
        # A fan of 3 to 10 corners (MAXIMUM_CORNERS, and rdp_backend.cpp's most_fan_corners): a word for the command,
        # then for each corner its quarter pixels across and down, as (x << 16) | (y & 0xffff), and its 15 bits of
        # depth, as z << 16.
        RSPQ_DefineCommand CCCmd_Fan, 4 + 8 * 3
        RSPQ_DefineCommand CCCmd_Fan, 4 + 8 * 4
        RSPQ_DefineCommand CCCmd_Fan, 4 + 8 * 5
        RSPQ_DefineCommand CCCmd_Fan, 4 + 8 * 6
        RSPQ_DefineCommand CCCmd_Fan, 4 + 8 * 7
        RSPQ_DefineCommand CCCmd_Fan, 4 + 8 * 8
        RSPQ_DefineCommand CCCmd_Fan, 4 + 8 * 9
        RSPQ_DefineCommand CCCmd_Fan, 4 + 8 * 10
        # The primitive colour: a word for the command, then the colour as 0xRRGGBBAA.
        RSPQ_DefineCommand CCCmd_PrimColor, 8
    RSPQ_EndOverlayHeader

    RSPQ_EmptySavedState

#define CORNER_SIZE 32
#define MAXIMUM_CORNERS 10
#define TRIANGLE_SPACE 0x60

    # The fan's corners as RDPQ_Triangle_Send_Async takes them, of which a command fills in only the position and the
    # depth: no clipping, every trivial-rejection flag set, and no colour, texture or W.
    .align 4
CORNERS: .dcb.b CORNER_SIZE * MAXIMUM_CORNERS

    .bss

    # Two triangles' RDP commands, and the space RDPQ_Triangle_Send_Async works in after each, taken in turns: one may be
    # on its way to RDRAM while the next is made.
    .align 4
TRIANGLES: .ds.b TRIANGLE_SPACE * 2

    .text

    #############################################################
    # CCCmd_Fan
    #
    # Draws the fan of triangles (0, 1, 2), (0, 2, 3), and so on, through the corners in the command, as TRIANGLE draws
    # each in the RDP's current mode, with a depth but no shade or texture.
    #############################################################
    .func CCCmd_Fan
CCCmd_Fan:
    #define from    s1
    #define to      s2
    #define left    s5
    #define current s6
    #define other   s7
    # The command's corners, after its first word, end where the queue's pointer stands.
    addiu from, rspq_dmem_buf_ptr, %lo(RSPQ_DMEM_BUFFER) + 4
    sub from, rspq_cmd_size
    addiu left, rspq_cmd_size, -4
    li to, %lo(CORNERS)
copy_corner:
    lw t0, 0(from)
    lw t1, 4(from)
    addiu from, 8
    addiu left, -8
    # The low byte of the depth's word holds the trivial-rejection flags.
    ori t1, 0xFF
    sw t0, 0(to)
    sw t1, 4(to)
    bgtz left, copy_corner
     addiu to, CORNER_SIZE

    # From here, `to` is where the corners end, and `from` the second corner of the next triangle.
    li from, %lo(CORNERS) + CORNER_SIZE
    li current, %lo(TRIANGLES)
    li other, %lo(TRIANGLES) + TRIANGLE_SPACE
fan_triangle:
    # rdpq's TRIANGLE command's word for a triangle with a depth: RDPQ_CMD_TRI | 1, as rdpq_triangle makes it.
    li a0, 0xC900
    li a1, %lo(CORNERS)
    move a2, from
    addiu a3, from, CORNER_SIZE
    li v0, 2
    jal RDPQ_Triangle_Send_Async
     move s3, current
    move t0, current
    move current, other
    move other, t0
    addiu from, CORNER_SIZE
    addiu t0, from, CORNER_SIZE
    bne t0, to, fan_triangle
     nop
    jal_and_j RDPQ_Triangle_Send_End, RSPQ_Loop

    # Nothing is clipped or culled: had RDPQ_Triangle_Send_Async found something to be, it would leave that triangle out.
RDPQ_Triangle_Clip:
RDPQ_Triangle_Cull:
    jr ra
     nop

    #undef from
    #undef to
    #undef left
    #undef current
    #undef other
    .endfunc

    #############################################################
    # CCCmd_PrimColor
    #
    # Sets the RDP's primitive colour to a1, with no level of detail, in the same command word rdpq sends. rdpq's own
    # record of the colour, which its partial updates of it read (rdpq_set_prim_color, rdpq_set_prim_lod_frac and
    # rdpq_set_detail_factor), is left as it was: the port calls none of them.
    #############################################################
    .func CCCmd_PrimColor
CCCmd_PrimColor:
    lui a0, 0xFA00
    jal_and_j RDPQ_Write8, RDPQ_Finalize
    .endfunc

#include <rsp_rdpq.inc>
