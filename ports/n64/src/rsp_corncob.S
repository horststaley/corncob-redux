############################################################
# rsp_corncob.S
#
# The game's own RSP commands, beside rdpq's: a flat, depth-tested polygon as a fan of triangles from its first corner,
# up to ten corners to a command, where rdpq takes each triangle's three corners in commands of their own; and the
# primitive colour, so that a polygon's colour and its triangles take no change of overlay between them, but for the
# first triangle after a change of mode, which goes through rdpq. The RSP sets each triangle up as rdpq's TRIANGLE
# command does, with libdragon's own routine. And a model's polygons as the game keeps them: two views and a model's
# turn and place, kept in the overlay's saved state, and a polygon of the model by the address of its corners, which
# the RSP reads, turns, projects and draws as a fan itself.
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
        # A view, into one of two slots: a word for the command, with the view in its lowest bit, then VIEWS (below)'s
        # first 16 bytes and its edges.
        RSPQ_DefineCommand CCCmd_View, 4 + 24
        # The turn and place of the model whose polygons come next: a word for the command, then TURN's first 32 bytes,
        # and the first 8 of each of its last two rows.
        RSPQ_DefineCommand CCCmd_Turn, 4 + 48
        # A model's polygon of up to POLYGON_CORNERS corners, turned by TURN and seen in a view: a word for the command,
        # with the corners' count in bits 20 to 23, the view in bit 19, whether the view looks back in bit 17 and the
        # depth the paint order gives a point infinitely far in the low 16; a word for the reach of a point's reciprocal
        # depth; and the address of its corners in RDRAM, each x, y and z of 16 bits. Then, with an anchor where its
        # depth is taken, of up to POLYGON_CORNERS - 1 corners, the anchor's x, y and z.
        RSPQ_DefineCommand CCCmd_Polygon, 12
        RSPQ_DefineCommand CCCmd_Polygon, 20
    RSPQ_EndOverlayHeader

    RSPQ_BeginSavedState
    # Rows of eight 16-bit lanes, a 32-bit number being its high half in one row and its low in the next. The model's
    # turn (x, y, z) and place: the depth's and the across's high halves; their low halves; the down's high halves, and
    # four lanes unused; their low halves, and four lanes unused.
    .align 4
TURN: .dcb.b 64
    # Each view's scales across and down in quarter pixels, and its middle across and down in quarter pixels less one
    # and a half: their high halves, then their low halves; and its edges in quarter pixels: left - 2, right, top - 2
    # and bottom.
VIEWS: .dcb.b 32 * 2
    RSPQ_EndSavedState

#define CORNER_SIZE 32
#define MAXIMUM_CORNERS 10
#define POLYGON_CORNERS 8
#define TRIANGLE_SPACE 0x60

    # The fan's corners as RDPQ_Triangle_Send_Async takes them, of which a command fills in only the position and the
    # depth: no clipping, every trivial-rejection flag set, and no colour, texture or W.
    .align 4
CORNERS:
    .rept MAXIMUM_CORNERS
    .long 0, 0xFF
    .dcb.b CORNER_SIZE - 8
    .endr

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
draw_fan:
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
    # CCCmd_View
    #
    # Keeps view a0 & 1's scales, middle and edges.
    #############################################################
    .func CCCmd_View
CCCmd_View:
    andi t0, a0, 1
    sll t0, 5
    addiu s1, t0, %lo(VIEWS)
    addiu s0, rspq_dmem_buf_ptr, %lo(RSPQ_DMEM_BUFFER) - 24
    jal copy_words
     li t2, 24
    j RSPQ_Loop
     nop
    .endfunc

    #############################################################
    # CCCmd_Turn
    #
    # Keeps the turn and place of the model whose polygons come next.
    #############################################################
    .func CCCmd_Turn
CCCmd_Turn:
    li s1, %lo(TURN)
    addiu s0, rspq_dmem_buf_ptr, %lo(RSPQ_DMEM_BUFFER) - 48
    jal copy_words
     li t2, 40
    li s1, %lo(TURN) + 48
    jal copy_words
     li t2, 8
    j RSPQ_Loop
     nop
    .endfunc

    # Copies t2 bytes, a multiple of 4, from s0 to s1, leaving each past what it copied.
copy_words:
    lw t0, 0(s0)
    addiu s0, 4
    addiu t2, -4
    sw t0, 0(s1)
    bgtz t2, copy_words
     addiu s1, 4
    jr ra
     nop

    #############################################################
    # CCCmd_Polygon
    #
    # Turns a model's polygon by TURN, projects it, and draws it as CCCmd_Fan draws its fan, unless every corner lies
    # beyond one of the view's edges. Each lane takes a corner; the lanes past the polygon's corners hold whatever
    # follows them in memory, and are left out, but for an anchor in the last. A point's place in the camera's space is
    # three 32-bit numbers, with as many bits below the point as TURN gives: its depth W and its across and down Y and
    # Z. Brought to [2^32, 2^33) by a power of two m, W is 1 + a: its reciprocal comes from the RSP's table and a step
    # of Newton-Raphson, to about 2^-16. The corner lands at the view's middle plus the scale times Y / W, in quarter
    # pixels, and its depth is the paint order's less the reciprocal depth's reach times m / (1 + a), rounded toward the
    # eye, and then moved along the polygon's plane (below).
    #############################################################
    .func CCCmd_Polygon
CCCmd_Polygon:
    #define vx      $v01
    #define vy      $v02
    #define vz      $v03
    #define h1      $v04
    #define l1      $v05
    #define h2      $v06
    #define l2      $v07
    #define edges   $v08
    #define wh      $v09
    #define wl      $v10
    #define yh      $v11
    #define yl      $v12
    #define zh      $v13
    #define zl      $v14
    #define vt_     $v15
    #define vm      $v16
    #define vsel    $v17
    #define vone    $v18
    #define va      $v19
    #define vy0     $v20
    #define vy1l    $v21
    #define vy1h    $v22
    #define vql     $v23
    #define vqh     $v24
    #define vreach  $v25
    #define vpx     $v26
    #define vpy     $v27
    #define vdepth  $v28
    #define vtmp    $v29
    #define view_   h2
    #define vpxl    $v01
    #define vpyl    $v02
    #define shown   s6
    #define corners s0
    #define count   s5
    # The view.
    srl t0, a0, 19
    andi t0, 1
    sll t0, 5
    addiu shown, t0, %lo(VIEWS)
    # The corners, brought from RDRAM, a lane each; lanes past them hold whatever follows, but for the anchor, if any,
    # in the last.
    move s0, a2
    li s4, %lo(TRIANGLES)
    jal DMAIn
     li t0, DMA_SIZE(8 * 6 + 8, 1)
    srl count, a0, 20
    andi count, 0xF
    lsv vx.e0, 0,s4
    lsv vy.e0, 2,s4
    lsv vz.e0, 4,s4
    lsv vx.e1, 6,s4
    lsv vy.e1, 8,s4
    lsv vz.e1, 10,s4
    lsv vx.e2, 12,s4
    lsv vy.e2, 14,s4
    lsv vz.e2, 16,s4
    lsv vx.e3, 18,s4
    lsv vy.e3, 20,s4
    lsv vz.e3, 22,s4
    lsv vx.e4, 24,s4
    lsv vy.e4, 26,s4
    lsv vz.e4, 28,s4
    lsv vx.e5, 30,s4
    lsv vy.e5, 32,s4
    lsv vz.e5, 34,s4
    lsv vx.e6, 36,s4
    lsv vy.e6, 38,s4
    lsv vz.e6, 40,s4
    lsv vx.e7, 42,s4
    lsv vy.e7, 44,s4
    lsv vz.e7, 46,s4
    li t0, 20
    bne rspq_cmd_size, t0, 1f
     addiu t0, rspq_dmem_buf_ptr, %lo(RSPQ_DMEM_BUFFER) - 8
    lsv vx.e7, 0,t0
    lsv vy.e7, 2,t0
    lsv vz.e7, 4,t0
1:
    li t0, %lo(TURN)
    lqv h1, 0x00,t0
    lqv l1, 0x10,t0
    lqv h2, 0x20,t0
    lqv l2, 0x30,t0
    lqv edges, 0x10,shown
    # The reach of reciprocal depth (a1) and the paint order's depth (a0's low half) in lanes 0, 1 and 2.
    mtc2 a1, vreach.e1
    srl t0, a1, 16
    mtc2 t0, vreach.e0
    mtc2 a0, vreach.e2

    # W, Y and Z, each the sum of the corner's coordinates times the turn's, high and low halves, and the place.
    vmudm vtmp, vx, l1.e0
    vmadh vtmp, vx, h1.e0
    vmadm vtmp, vy, l1.e1
    vmadh vtmp, vy, h1.e1
    vmadm vtmp, vz, l1.e2
    vmadh vtmp, vz, h1.e2
    vsar wh, COP2_ACC_HI
    vsar wl, COP2_ACC_MD
    vaddc wl, wl, l1.e3
    vadd wh, wh, h1.e3
    vmudm vtmp, vx, l1.e4
    vmadh vtmp, vx, h1.e4
    vmadm vtmp, vy, l1.e5
    vmadh vtmp, vy, h1.e5
    vmadm vtmp, vz, l1.e6
    vmadh vtmp, vz, h1.e6
    vsar yh, COP2_ACC_HI
    vsar yl, COP2_ACC_MD
    vaddc yl, yl, l1.e7
    vadd yh, yh, h1.e7
    vmudm vtmp, vx, l2.e0
    vmadh vtmp, vx, h2.e0
    vmadm vtmp, vy, l2.e1
    vmadh vtmp, vy, h2.e1
    vmadm vtmp, vz, l2.e2
    vmadh vtmp, vz, h2.e2
    vsar zh, COP2_ACC_HI
    vsar zl, COP2_ACC_MD
    vaddc zl, zl, l2.e3
    vadd zh, zh, h2.e3
    # The view's scales and middle, where the down's turn was.
    lqv view_, 0x00,shown
    # A view looking back reverses depth.
    srl t0, a0, 17
    andi t0, 1
    beqz t0, 1f
     nop
    vsubc wl, vzero, wl
    vsub wh, vzero, wh
1:

    # m: W's high half is at least 4 (rdp_backend.cpp sees to it), and doubling it until it reaches [2^14, 2^15) takes
    # m / 4 of it.
    vxor vone, vzero, K1
    vxor vm, vzero, K4
    vor vt_, vzero, wh
    vge vtmp, vt_, K128
    vmrg vsel, vone, K256
    vmudn vt_, vt_, vsel
    vmudn vm, vm, vsel
    vge vtmp, vt_, K2048
    vmrg vsel, vone, K16
    vmudn vt_, vt_, vsel
    vmudn vm, vm, vsel
    vge vtmp, vt_, K8192
    vmrg vsel, vone, K4
    vmudn vt_, vt_, vsel
    vmudn vm, vm, vsel
    vge vtmp, vt_, K16384
    vmrg vsel, vone, K2
    vmudn vt_, vt_, vsel
    vmudn vm, vm, vsel
    # a, the fraction of W * m / 2^32, and Y and Z times m / 2^16, in 16.16.
    vmudn vtmp, wl, vm
    vmadh vtmp, wh, vm
    vsar va, COP2_ACC_MD
    vmudn vtmp, yl, vm
    vmadh vtmp, yh, vm
    vsar yh, COP2_ACC_HI
    vsar yl, COP2_ACC_MD
    vmudn vtmp, zl, vm
    vmadh vtmp, zh, vm
    vsar zh, COP2_ACC_HI
    vsar zl, COP2_ACC_MD

    # 1 / (1 + a): the table's 2^31 / (2^16 + a), doubled, is y0, in 0.16; then y1 = y0 (2 - (1 + a) y0), in 16.16.
    vrcph vtmp.e0, vone.e0
    vrcpl vy0.e0, va.e0
    vrcph vtmp.e1, vone.e1
    vrcpl vy0.e1, va.e1
    vrcph vtmp.e2, vone.e2
    vrcpl vy0.e2, va.e2
    vrcph vtmp.e3, vone.e3
    vrcpl vy0.e3, va.e3
    vrcph vtmp.e4, vone.e4
    vrcpl vy0.e4, va.e4
    vrcph vtmp.e5, vone.e5
    vrcpl vy0.e5, va.e5
    vrcph vtmp.e6, vone.e6
    vrcpl vy0.e6, va.e6
    vrcph vtmp.e7, vone.e7
    vrcpl vy0.e7, va.e7
    vmudn vy0, vy0, K2
    vmudl vtmp, va, vy0
    vmadn vql, vy0, K1
    vmadh vqh, vzero, vzero
    vsubc vql, vzero, vql
    vxor vtmp, vzero, K2
    vsub vqh, vtmp, vqh
    vmudl vtmp, vy0, vql
    vmadn vy1l, vy0, vqh
    vmadh vy1h, vzero, vzero

    # Across: the middle plus the scale times Y / W, in quarter pixels, 16.16.
    vmudl vtmp, yl, vy1l
    vmadm vtmp, yh, vy1l
    vmadn vql, yl, vy1h
    vmadh vqh, yh, vy1h
    vmudl vtmp, vql, view_.e4
    vmadm vtmp, vqh, view_.e4
    vmadn vpxl, vql, view_.e0
    vmadh vpx, vqh, view_.e0
    vaddc vpxl, vpxl, view_.e6
    vadd vpx, vpx, view_.e2
    # Down, likewise.
    vmudl vtmp, zl, vy1l
    vmadm vtmp, zh, vy1l
    vmadn vql, zl, vy1h
    vmadh vqh, zh, vy1h
    vmudl vtmp, vql, view_.e5
    vmadm vtmp, vqh, view_.e5
    vmadn vpyl, vql, view_.e1
    vmadh vpy, vqh, view_.e1
    vaddc vpyl, vpyl, view_.e7
    vadd vpy, vpy, view_.e3
    # Depth: the paint order's less the reach times m y1, rounded up.
    vmudn vql, vy1l, vm
    vmadh vqh, vy1h, vm
    vmudl vtmp, vql, vreach.e1
    vmadm vtmp, vqh, vreach.e1
    vmadn vql, vql, vreach.e0
    vmadh vqh, vqh, vreach.e0
    vsubc vtmp, vzero, vql
    vsub vdepth, vzero, vqh
    vadd vdepth, vdepth, vreach.e2
    # An anchored polygon takes its anchor's depth at every corner.
    li t0, 20
    bne rspq_cmd_size, t0, plane_depth
     nop
    j polygon_edges
     vor vdepth, vzero, vdepth.e7

    # Each corner lands on the quarter pixel half a pixel up and left of the nearest, (floor across, floor down), as the
    # processor places them, and takes the depth of the polygon's plane there, as the processor works it out, so that
    # polygons in one plane agree on it: its own, moved along the plane's gradient on the screen by as far as it was
    # moved, 0.5 less the fraction of a quarter it was at, across and down. The plane is the one through the polygon's
    # corners in screen space and depth that its diagonals span, as plane_of takes them in rdp_backend.cpp: corners 0, 1
    # and 2 of a triangle, and 0 to n / 2 and n / 4 to 3n / 4 of n more. Its normal (Nx, Ny, Nz) is across the
    # diagonals, in sixteenths of a quarter pixel for a polygon whose diagonals each span -1024 to 1023 quarters across
    # and down, and whole quarters beyond, and half the depth; the corner's depth moves by -2 (Nx dx + Ny dy) / Nz, from
    # the reciprocal of Nz brought to [2^14, 2^15), Nx and Ny with it. A polygon all but edge on (|Nz| below 16) keeps
    # its corners' own depths, as does one whose Nx or Ny would leave [-2^30, 2^30) brought up with Nz. A polygon that
    # animation has bent out of one plane keeps each corner's own depth too, but for the move to its quarter pixel,
    # which takes the diagonals' plane: at most half a quarter pixel across and down of it.
    #define vfx     $v03
    #define vfy     $v04
    #define vz2     $v05
    #define vga     $v07
    #define vgb     $v09
    #define vgc     $v10
    #define vgd     $v11
    #define vu      $v12
    #define vv      $v13
    #define vu1     $v14
    #define vv1     $v15
    #define vu2     $v16
    #define vv2     $v17
    #define vnh     $v18
    #define vnl     $v19
    #define vcoef   $v20
    #define vdx     $v21
    #define vdy     $v22
    #define vsh     $v23
    #define vsm     $v24
    #define vk      $v25
plane_depth:
    li s1, %lo(TRIANGLES)
    vsra vz2, vdepth, 1
    vxor vk, vzero, K16
    vmudl vtmp, vpxl, K16
    vmadn vfx, vk, vpx
    vmudl vtmp, vpyl, K16
    vmadn vfy, vk, vpy
    sqv vpx, 0x00,s1
    sqv vpy, 0x10,s1
    sqv vz2, 0x20,s1
    sqv vfx, 0x30,s1
    sqv vfy, 0x40,s1
    sqv vz2, 0x50,s1
    # The diagonals' lanes: a is 0; b, c and d in t1, t2 and t3.
    li t0, 3
    bne count, t0, 2f
     srl t1, count, 2
    li t1, 1
    li t2, 2
    b 3f
     li t3, 0
2:
    srl t2, count, 1
    sll t3, count, 1
    addu t3, count
    srl t3, 2
3:
    jal plane_diagonals
     nop
    # Whole quarters, or sixteenths for a polygon whose diagonals each span -1024 to 1023 quarters across and down.
    li v1, 3
    mfc2 t4, vu.e0
    mfc2 t5, vu.e1
    mfc2 t6, vv.e0
    mfc2 t8, vv.e1
    sra t0, t4, 31
    xor t4, t0
    sra t0, t5, 31
    xor t5, t0
    sra t0, t6, 31
    xor t6, t0
    sra t0, t8, 31
    xor t8, t0
    or t4, t5
    or t4, t6
    or t4, t8
    srl t4, 10
    bnez t4, 4f
     nop
    li v1, 7
    jal plane_diagonals
     addiu s1, 0x30
4:
    # The normal, in lanes 0 to 2.
    vmov vu1.e0, vu.e1
    vmov vu1.e1, vu.e2
    vmov vu1.e2, vu.e0
    vmov vv1.e0, vv.e2
    vmov vv1.e1, vv.e0
    vmov vv1.e2, vv.e1
    vmov vu2.e0, vu.e2
    vmov vu2.e1, vu.e0
    vmov vu2.e2, vu.e1
    vmov vv2.e0, vv.e1
    vmov vv2.e1, vv.e2
    vmov vv2.e2, vv.e0
    vsubc vu2, vzero, vu2
    vmudh vtmp, vu1, vv1
    vmadh vtmp, vu2, vv2
    vsar vnh, COP2_ACC_HI
    vsar vnl, COP2_ACC_MD
    mfc2 t4, vnh.e0
    mfc2 t0, vnl.e0
    sll t4, 16
    andi t0, 0xFFFF
    or t4, t0
    mfc2 t5, vnh.e1
    mfc2 t0, vnl.e1
    sll t5, 16
    andi t0, 0xFFFF
    or t5, t0
    mfc2 t6, vnh.e2
    mfc2 t0, vnl.e2
    sll t6, 16
    andi t0, 0xFFFF
    or t6, t0
    # |Nz| in t8, brought to [2^14, 2^15) by shifting it right t9 places (left, when negative).
    sra t0, t6, 31
    xor t8, t6, t0
    sub t8, t0
    srl t0, t8, 4
    beqz t0, polygon_edges
     li t9, 0
5:
    srl t0, t8, 15
    beqz t0, 6f
     nop
    srl t8, 1
    b 5b
     addiu t9, 1
6:
    srl t0, t8, 14
    bnez t0, 7f
     nop
    sll t8, 1
    b 6b
     addiu t9, -1
7:
    bltz t9, 8f
     sub t0, zero, t9
    srav t4, t4, t9
    srav t5, t5, t9
    b 9f
     srav t6, t6, t9
8:
    # Shifted left, Nx and Ny must stay in [-2^30, 2^30).
    sra t1, t4, 31
    xor t1, t4
    sra t2, t5, 31
    xor t2, t5
    or t1, t2
    li t2, 30
    sub t2, t0
    srlv t1, t1, t2
    bnez t1, polygon_edges
     nop
    sllv t4, t4, t0
    sllv t5, t5, t0
    sllv t6, t6, t0
9:
    # The reciprocal of Nz, as 2^31 / Nz, times 2^3 for whole quarters or 2^7 for sixteenths (v1).
    mtc2 t6, vtmp.e0
    vrcp vsm.e0, vtmp.e0
    vrcph vsh.e0, vzero.e0
    mfc2 t0, vsh.e0
    mfc2 t1, vsm.e0
    sll t0, 16
    andi t1, 0xFFFF
    or t0, t1
    sllv t0, t0, v1
    mtc2 t4, vcoef.e0
    srl t1, t4, 16
    mtc2 t1, vcoef.e1
    mtc2 t5, vcoef.e2
    srl t1, t5, 16
    mtc2 t1, vcoef.e3
    mtc2 t0, vcoef.e4
    srl t1, t0, 16
    mtc2 t1, vcoef.e5
    # How far each corner moved, in quarters by 2^15: 2^14 less half its fraction; and the depth along the plane. The
    # normal's vsubc left a borrow, which vsub would take: cleared first.
    vaddc vdx, vzero, vzero
    vxor vk, vzero, K16384
    vmudl vtmp, vpxl, K32768
    vsub vdx, vk, vtmp
    vmudl vtmp, vpyl, K32768
    vsub vdy, vk, vtmp
    vmudm vtmp, vdx, vcoef.e0
    vmadh vtmp, vdx, vcoef.e1
    vmadm vtmp, vdy, vcoef.e2
    vmadh vtmp, vdy, vcoef.e3
    vsar vsh, COP2_ACC_HI
    vsar vsm, COP2_ACC_MD
    vmudl vtmp, vsm, vcoef.e4
    vmadm vtmp, vsh, vcoef.e4
    vmadn vtmp, vsm, vcoef.e5
    vmadh vtmp, vsh, vcoef.e5
    vsub vdepth, vdepth, vtmp
    # No lower than -16384, which the RDP takes as nearest of all: below it, its depth would wrap round to the farthest.
    vsub vtmp, vzero, K16384
    vge vdepth, vdepth, vtmp
polygon_edges:
    # No carry or comparison left for the tests below.
    vaddc vtmp, vzero, vzero
    # Nothing to draw when every corner lies beyond one edge: the lanes past the corners count as beyond every one.
    li t1, 0xFF
    sllv t1, t1, count
    vlt vtmp, vpx, edges.e0
    cfc2 t0, COP2_CTRL_VCC
    or t0, t1
    andi t0, 0xFF
    li t2, 0xFF
    beq t0, t2, polygon_done
    vge vtmp, vpx, edges.e1
    cfc2 t0, COP2_CTRL_VCC
    or t0, t1
    andi t0, 0xFF
    beq t0, t2, polygon_done
    vlt vtmp, vpy, edges.e2
    cfc2 t0, COP2_CTRL_VCC
    or t0, t1
    andi t0, 0xFF
    beq t0, t2, polygon_done
    vge vtmp, vpy, edges.e3
    cfc2 t0, COP2_CTRL_VCC
    or t0, t1
    andi t0, 0xFF
    beq t0, t2, polygon_done
     li s1, %lo(CORNERS)
    addiu t3, s1, CORNER_SIZE * 4
    # The corners for the fan: each one's quarter pixels across and down, and its depth.
    ssv vpx.e0, CORNER_SIZE * 0 + 0,s1
    ssv vpy.e0, CORNER_SIZE * 0 + 2,s1
    ssv vdepth.e0, CORNER_SIZE * 0 + 4,s1
    ssv vpx.e1, CORNER_SIZE * 1 + 0,s1
    ssv vpy.e1, CORNER_SIZE * 1 + 2,s1
    ssv vdepth.e1, CORNER_SIZE * 1 + 4,s1
    ssv vpx.e2, CORNER_SIZE * 2 + 0,s1
    ssv vpy.e2, CORNER_SIZE * 2 + 2,s1
    ssv vdepth.e2, CORNER_SIZE * 2 + 4,s1
    ssv vpx.e3, CORNER_SIZE * 3 + 0,s1
    ssv vpy.e3, CORNER_SIZE * 3 + 2,s1
    ssv vdepth.e3, CORNER_SIZE * 3 + 4,s1
    ssv vpx.e4, CORNER_SIZE * 0 + 0,t3
    ssv vpy.e4, CORNER_SIZE * 0 + 2,t3
    ssv vdepth.e4, CORNER_SIZE * 0 + 4,t3
    ssv vpx.e5, CORNER_SIZE * 1 + 0,t3
    ssv vpy.e5, CORNER_SIZE * 1 + 2,t3
    ssv vdepth.e5, CORNER_SIZE * 1 + 4,t3
    ssv vpx.e6, CORNER_SIZE * 2 + 0,t3
    ssv vpy.e6, CORNER_SIZE * 2 + 2,t3
    ssv vdepth.e6, CORNER_SIZE * 2 + 4,t3
    ssv vpx.e7, CORNER_SIZE * 3 + 0,t3
    ssv vpy.e7, CORNER_SIZE * 3 + 2,t3
    ssv vdepth.e7, CORNER_SIZE * 3 + 4,t3
    sll t0, count, 5
    j draw_fan
     addiu s2, t0, %lo(CORNERS)
polygon_done:
    j RSPQ_Loop
     nop

    # The corners at lanes 0 and t1 to t3 of the rows across, down and half depth at s1, s1 + 16 and s1 + 32: the
    # diagonals u (lane c less lane a) and v (lane d less lane b), across, down and half depth in lanes 0 to 2.
plane_diagonals:
    sll t4, t1, 1
    addu t4, s1
    sll t5, t2, 1
    addu t5, s1
    sll t6, t3, 1
    addu t6, s1
    lsv vga.e0, 0x00,s1
    lsv vga.e1, 0x10,s1
    lsv vga.e2, 0x20,s1
    lsv vgb.e0, 0x00,t4
    lsv vgb.e1, 0x10,t4
    lsv vgb.e2, 0x20,t4
    lsv vgc.e0, 0x00,t5
    lsv vgc.e1, 0x10,t5
    lsv vgc.e2, 0x20,t5
    lsv vgd.e0, 0x00,t6
    lsv vgd.e1, 0x10,t6
    lsv vgd.e2, 0x20,t6
    vsubc vu, vgc, vga
    jr ra
     vsubc vv, vgd, vgb
    #undef vx
    #undef vy
    #undef vz
    #undef h1
    #undef l1
    #undef h2
    #undef l2
    #undef edges
    #undef wh
    #undef wl
    #undef yh
    #undef yl
    #undef zh
    #undef zl
    #undef vt_
    #undef vm
    #undef vsel
    #undef vone
    #undef va
    #undef vy0
    #undef vy1l
    #undef vy1h
    #undef vql
    #undef vqh
    #undef vreach
    #undef vpx
    #undef vpy
    #undef vdepth
    #undef vtmp
    #undef shown
    #undef corners
    #undef count
    #undef view_
    #undef vfx
    #undef vfy
    #undef vz2
    #undef vga
    #undef vgb
    #undef vgc
    #undef vgd
    #undef vu
    #undef vv
    #undef vu1
    #undef vv1
    #undef vu2
    #undef vv2
    #undef vnh
    #undef vnl
    #undef vcoef
    #undef vdx
    #undef vdy
    #undef vsh
    #undef vsm
    #undef vk
    #undef vpxl
    #undef vpyl
    .endfunc

    #############################################################
    # CCCmd_PrimColor
    #
    # Sets the RDP's primitive colour to a1, with no level of detail, in the same command word rdpq sends. rdpq's own
    # record of the colour, which its partial updates read (rdpq_set_prim_color, rdpq_set_prim_lod_frac and
    # rdpq_set_detail_factor), is left as it was: the port calls none of them.
    #############################################################
    .func CCCmd_PrimColor
CCCmd_PrimColor:
    lui a0, 0xFA00
    jal_and_j RDPQ_Write8, RDPQ_Finalize
    .endfunc

#include <rsp_rdpq.inc>
