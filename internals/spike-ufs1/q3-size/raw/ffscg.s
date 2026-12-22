         COPY  PDPTOP
         CSECT
* Program text area
         DS    0F
* X-func ffs_mount prologue
FFS@MOUN PDPPRLG CINDEX=0,FRAME=104,BASER=12,ENTRY=YES
         B     @@FEN0
         LTORG
@@FEN0   EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG0    EQU   *
         LR    11,1
         L     10,=A(@@PGT0)
* Function ffs_mount code
         L     9,4(11)
         L     8,8(11)
         L     7,0(11)
         SLR   3,3
         LA    2,1416(0,0)
         
*** MEMSET ***
         LR    14,7           => target (s)
         LR    15,2           => length (n)
         SLR   0,0             => source (NULL)
         LR    1,3            fill character
         SLL   1,24            move fill to high byte
         MVCL  14,0            Set target to fill character
         MVC   1384(12,7),0(9)
         MVC   88(4,13),=F'8192'
         LA    1,88(,13)
         L     15,=V(MALLOC)
         BALR  14,15
         LR    6,15
         LA    15,12(0,0)
         LTR   6,6
         BE    @@L1
         MVC   88(4,13),8(9)
         MVC   92(4,13),=F'16'
         ST    6,96(13)
         MVC   100(4,13),=F'8192'
         L     2,0(9)
         LA    1,88(,13)
         LA    15,0(2)
         BALR  14,15
         LTR   15,15
         BE    @@L4
         ST    6,88(13)
         LA    1,88(,13)
         L     15,=V(FREE)
         BALR  14,15
         LA    15,5(0,0)
         B     @@L1
@@L4     EQU   *
         L     12,0(,10)
         LR    4,7
         LA    5,1380(0,0)
         LR    2,6
         LR    3,5
         MVCL  4,2
         ST    6,88(13)
         LA    1,88(,13)
         L     15,=V(FREE)
         BALR  14,15
         L     2,1372(7)
         L     3,=F'72020'
         CR    2,3
         BNE   @@L6
         L     2,44(7)
         LTR   2,2
         BNH   @@L6
         L     2,48(7)
         LA    5,511(0,0)
         CR    2,5
         BNH   @@L6
         L     3,=F'8192'
         CR    2,3
         BH    @@L6
         L     2,160(7)
         C     2,48(7)
         BH    @@L6
         L     2,156(7)
         LTR   2,2
         BH    @@L5
@@L6     EQU   *
         L     12,0(,10)
         LA    15,117(0,0)
         B     @@L1
@@L5     EQU   *
         L     12,0(,10)
         LTR   8,8
         BH    @@L7
         LA    8,1(0,0)
@@L7     EQU   *
         L     12,0(,10)
         L     2,44(7)
         CR    2,8
         BNL   @@L8
         LR    8,2
@@L8     EQU   *
         L     12,0(,10)
         L     5,0(11)
         ST    8,1408(5)
         MVC   88(4,13),=F'1'
         MVC   92(4,13),156(7)
         LA    1,88(,13)
         L     15,=V(CALLOC)
         BALR  14,15
         ST    15,1380(5)
         ST    8,88(13)
         MVC   92(4,13),=F'12'
         LA    1,88(,13)
         L     15,=V(CALLOC)
         BALR  14,15
         ST    15,1396(5)
         ST    8,88(13)
         MVC   92(4,13),160(7)
         LA    1,88(,13)
         L     15,=V(CALLOC)
         BALR  14,15
         ST    15,1400(5)
         MVC   88(4,13),=F'1'
         MVC   92(4,13),48(7)
         LA    1,88(,13)
         L     15,=V(CALLOC)
         BALR  14,15
         ST    15,1404(5)
         L     2,1380(5)
         LTR   2,2
         BE    @@L10
         L     2,1396(5)
         LTR   2,2
         BE    @@L10
         L     2,1400(5)
         LTR   2,2
         BE    @@L10
         LTR   15,15
         BNE   @@L9
@@L10    EQU   *
         L     12,0(,10)
         MVC   88(4,13),0(11)
         LA    1,88(,13)
         L     15,=V(FFS@UNMO)
         BALR  14,15
         LA    15,12(0,0)
         B     @@L1
@@L9     EQU   *
         L     12,0(,10)
         SLR   4,4
         CR    4,8
         BNL   @@L17
@@L14    EQU   *
         L     2,0(11)
         L     3,1396(2)
         LR    2,4
         SLL   2,1
         AR    2,4
         SLL   2,2
         L     5,=F'-1'
         ST    5,0(2,3)
         A     4,=F'1'
         CR    4,8
         BL    @@L14
@@L17    EQU   *
         L     12,0(,10)
         MVC   88(4,13),8(9)
         L     2,152(7)
         L     3,100(7)
         SLL   2,0(3)
         ST    2,92(13)
         L     5,0(11)
         MVC   96(4,13),1380(5)
         MVC   100(4,13),156(7)
         L     2,0(9)
         LA    1,88(,13)
         LA    15,0(2)
         BALR  14,15
         LTR   15,15
         BE    @@L15
         MVC   88(4,13),0(11)
         LA    1,88(,13)
         L     15,=V(FFS@UNMO)
         BALR  14,15
         LA    15,5(0,0)
         B     @@L1
@@L15    EQU   *
         L     12,0(,10)
         MVI   208(7),0
         MVI   210(7),0
         SLR   15,15
@@L1     EQU   *
         L     12,0(,10)
* Function ffs_mount epilogue
         PDPEPIL
* Function ffs_mount literal pool
         DS    0F
         LTORG
* Function ffs_mount page table
         DS    0F
@@PGT0   EQU   *
         DC    A(@@PG0)
         DS    0F
* Function flush_slot,F2 prologue
@@F2     PDPPRLG CINDEX=1,FRAME=104,BASER=12,ENTRY=NO
         B     @@FEN1
         LTORG
@@FEN1   EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG1    EQU   *
         LR    11,1
         L     10,=A(@@PGT1)
* Function flush_slot code
         SLR   6,6
         SLR   7,7
         LR    4,6
         LR    5,7
         LR    8,6
         LR    9,7
         L     3,0(11)
         L     2,4(11)
         SLL   2,1
         A     2,4(11)
         LR    15,2
         SLL   15,2
         A     15,1396(3)
         L     2,0(15)
         LTR   2,2
         BL    @@L20
         L     2,4(15)
         LTR   2,2
         BNE   @@L19
@@L20    EQU   *
         L     12,0(,10)
         SLR   15,15
         B     @@L18
@@L19    EQU   *
         L     12,0(,10)
         MVC   4(4,15),=F'0'
         L     2,0(11)
         MVC   88(4,13),1392(2)
         L     7,188(3)
         L     2,0(15)
         MR    6,2
         L     2,28(3)
         X     2,=F'-1'
         LR    5,2
         N     5,0(15)
         L     2,24(3)
         MR    4,2
         LR    2,5
         AR    2,7
         A     2,12(3)
         L     4,100(3)
         SLL   2,0(4)
         ST    2,92(13)
         L     9,4(11)
         L     2,160(3)
         MR    8,2
         L     4,0(11)
         L     2,1400(4)
         AR    2,9
         ST    2,96(13)
         MVC   100(4,13),160(3)
         L     2,1388(4)
         LA    1,88(,13)
         LA    15,0(2)
         BALR  14,15
@@L18    EQU   *
         L     12,0(,10)
* Function flush_slot epilogue
         PDPEPIL
* Function flush_slot literal pool
         DS    0F
         LTORG
* Function flush_slot page table
         DS    0F
@@PGT1   EQU   *
         DC    A(@@PG1)
         DS    0F
* X-func ffs_cgget prologue
FFS@CGGE PDPPRLG CINDEX=2,FRAME=136,BASER=12,ENTRY=YES
         B     @@FEN2
         LTORG
@@FEN2   EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG2    EQU   *
         LR    11,1
         L     10,=A(@@PGT2)
* Function ffs_cgget code
         SLR   2,2
         SLR   3,3
         ST    2,104(13)
         ST    3,4+104(13)
         ST    2,112(13)
         ST    3,4+112(13)
         ST    2,120(13)
         ST    3,4+120(13)
         ST    2,128(13)
         ST    3,4+128(13)
         L     7,0(11)
         LR    9,7
         L     3,12(11)
         MVC   0(4,3),=F'0'
         L     2,44(7)
         CL    2,4(11)
         BH    @@L22
         MVC   0(4,3),=F'22'
         SLR   15,15
         B     @@L21
@@L43    EQU   *
         LR    6,5
         B     @@L30
@@L22    EQU   *
         L     12,0(,10)
         L     2,1412(7)
         A     2,=F'1'
         ST    2,1412(7)
         SLR   5,5
         L     2,1408(7)
         LTR   2,2
         BNH   @@L41
@@L28    EQU   *
         L     4,1396(7)
         LR    2,5
         SLL   2,1
         AR    2,5
         LR    3,2
         SLL   3,2
         L     2,0(3,4)
         CL    2,4(11)
         BNE   @@L25
         L     8,1412(7)
         ST    8,8(3,4)
         L     2,8(11)
         LTR   2,2
         BE    @@L27
         L     2,1396(7)
         LA    4,1(0,0)
         ST    4,4(3,2)
@@L27    EQU   *
         L     12,0(,10)
         ST    5,108(13)
         L     2,104(13)
         L     3,4+104(13)
         L     9,160(9)
         MR    2,9
         ST    2,104(13)
         ST    3,4+104(13)
         L     15,108(13)
         A     15,1400(7)
         B     @@L21
@@L25    EQU   *
         L     12,0(,10)
         A     5,=F'1'
         L     2,1408(7)
         CR    2,5
         BH    @@L28
@@L41    EQU   *
         L     12,0(,10)
         SLR   6,6
         LR    5,6
         L     2,1408(7)
         LTR   2,2
         BNH   @@L30
         L     8,1396(7)
         LR    15,2
@@L34    EQU   *
         LR    2,5
         SLL   2,1
         AR    2,5
         SLL   2,2
         L     2,0(2,8)
         LTR   2,2
         BL    @@L43
         L     4,1396(7)
         LR    3,5
         SLL   3,1
         AR    3,5
         SLL   3,2
         LR    2,6
         SLL   2,1
         AR    2,6
         SLL   2,2
         L     3,8(3,4)
         CL    3,8(2,4)
         BNL   @@L31
         LR    6,5
@@L31    EQU   *
         L     12,0(,10)
         A     5,=F'1'
         CR    15,5
         BH    @@L34
@@L30    EQU   *
         L     12,0(,10)
         ST    7,88(13)
         ST    6,92(13)
         LA    1,88(,13)
         L     15,=A(@@F2)
         BALR  14,15
         LTR   15,15
         BE    @@L35
         L     3,12(11)
         MVC   0(4,3),=F'5'
         SLR   15,15
         B     @@L21
@@L35    EQU   *
         L     12,0(,10)
         ST    6,116(13)
         L     2,112(13)
         L     3,4+112(13)
         L     4,160(9)
         MR    2,4
         ST    2,112(13)
         ST    3,4+112(13)
         L     5,116(13)
         A     5,1400(7)
         L     3,1396(7)
         LR    2,6
         SLL   2,1
         AR    2,6
         SLL   2,2
         L     8,=F'-1'
         ST    8,0(2,3)
         MVC   88(4,13),1392(7)
         L     2,4(11)
         ST    2,124(13)
         L     2,120(13)
         L     3,4+120(13)
         L     4,188(9)
         MR    2,4
         ST    2,120(13)
         ST    3,4+120(13)
         L     2,28(9)
         X     2,=F'-1'
         N     2,4(11)
         ST    2,132(13)
         L     2,128(13)
         L     3,4+128(13)
         L     4,24(9)
         MR    2,4
         ST    2,128(13)
         ST    3,4+128(13)
         L     2,132(13)
         L     8,124(13)
         AR    2,8
         A     2,12(9)
         L     3,100(9)
         SLL   2,0(3)
         ST    2,92(13)
         ST    5,96(13)
         MVC   100(4,13),160(9)
         L     2,1384(7)
         LA    1,88(,13)
         LA    15,0(2)
         BALR  14,15
         LTR   15,15
         BE    @@L36
         L     4,12(11)
         MVC   0(4,4),=F'5'
         SLR   15,15
         B     @@L21
@@L36    EQU   *
         L     12,0(,10)
         L     2,4(5)
         L     8,=F'590421'
         CLR   2,8
         BNE   @@L38
         L     2,12(5)
         CL    2,4(11)
         BE    @@L37
@@L38    EQU   *
         L     12,0(,10)
         L     2,12(11)
         MVC   0(4,2),=F'117'
         SLR   15,15
         B     @@L21
@@L37    EQU   *
         L     12,0(,10)
         L     2,1396(7)
         LR    3,6
         SLL   3,1
         AR    3,6
         SLL   3,2
         L     4,4(11)
         ST    4,0(3,2)
         L     4,1396(7)
         L     8,8(11)
         LPR   2,8
         LCR   2,2
         SRL   2,31
         ST    2,4(3,4)
         L     3,1396(7)
         LR    2,6
         SLL   2,1
         AR    2,6
         SLL   2,2
         L     7,1412(7)
         ST    7,8(2,3)
         LR    15,5
@@L21    EQU   *
         L     12,0(,10)
* Function ffs_cgget epilogue
         PDPEPIL
* Function ffs_cgget literal pool
         DS    0F
         LTORG
* Function ffs_cgget page table
         DS    0F
@@PGT2   EQU   *
         DC    A(@@PG2)
         DS    0F
* X-func ffs_cgmod prologue
FFS@CGMO PDPPRLG CINDEX=3,FRAME=88,BASER=12,ENTRY=YES
         B     @@FEN3
         LTORG
@@FEN3   EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG3    EQU   *
         LR    11,1
         L     10,=A(@@PGT3)
* Function ffs_cgmod code
         L     3,0(11)
         L     4,4(11)
         S     4,1400(3)
         L     2,160(3)
         SLR   5,5
         CLR   2,4
         BH    @@L47
         LTR   2,2
         BL    @@L46
         LA    6,1(0,0)
         CLR   2,6
         BE    @@L45
         SRDL  4,32
         DR    4,2
         B     @@L47
@@L45    EQU   *
         L     12,0(,10)
         LR    5,4
         B     @@L47
@@L46    EQU   *
         L     12,0(,10)
         LA    5,1(0,0)
@@L47    EQU   *
         L     12,0(,10)
         L     3,1396(3)
         LR    2,5
         SLL   2,1
         AR    2,5
         SLL   2,2
         LA    4,1(0,0)
         ST    4,4(2,3)
* Function ffs_cgmod epilogue
         PDPEPIL
* Function ffs_cgmod literal pool
         DS    0F
         LTORG
* Function ffs_cgmod page table
         DS    0F
@@PGT3   EQU   *
         DC    A(@@PG3)
         DS    0F
* X-func ffs_sync prologue
FFS@SYNC PDPPRLG CINDEX=4,FRAME=104,BASER=12,ENTRY=YES
         B     @@FEN4
         LTORG
@@FEN4   EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG4    EQU   *
         LR    11,1
         L     10,=A(@@PGT4)
* Function ffs_sync code
         L     6,0(11)
         LR    8,6
         SLR   9,9
         LR    3,9
         L     2,1408(6)
         LTR   2,2
         BNH   @@L58
@@L53    EQU   *
         ST    6,88(13)
         ST    3,92(13)
         LA    1,88(,13)
         L     15,=A(@@F2)
         BALR  14,15
         LTR   15,15
         BE    @@L51
         LA    9,5(0,0)
@@L51    EQU   *
         L     12,0(,10)
         A     3,=F'1'
         L     2,1408(6)
         CR    2,3
         BH    @@L53
@@L58    EQU   *
         L     12,0(,10)
         MVC   88(4,13),1392(6)
         L     2,152(8)
         L     3,100(8)
         SLL   2,0(3)
         ST    2,92(13)
         MVC   96(4,13),1380(6)
         MVC   100(4,13),156(8)
         L     2,1388(6)
         LA    1,88(,13)
         LA    15,0(2)
         BALR  14,15
         LTR   15,15
         BE    @@L54
         LA    9,5(0,0)
@@L54    EQU   *
         L     12,0(,10)
         MVC   88(4,13),=F'1'
         MVC   92(4,13),=F'8192'
         LA    1,88(,13)
         L     15,=V(CALLOC)
         BALR  14,15
         LR    7,15
         LA    15,12(0,0)
         LTR   7,7
         BE    @@L48
         LR    4,7
         LA    5,1380(0,0)
         LR    2,8
         LR    3,5
         MVCL  4,2
         MVC   88(4,13),1392(6)
         MVC   92(4,13),=F'16'
         ST    7,96(13)
         MVC   100(4,13),=F'8192'
         L     2,1388(6)
         LA    1,88(,13)
         LA    15,0(2)
         BALR  14,15
         LTR   15,15
         BE    @@L56
         LA    9,5(0,0)
@@L56    EQU   *
         L     12,0(,10)
         ST    7,88(13)
         LA    1,88(,13)
         L     15,=V(FREE)
         BALR  14,15
         MVI   208(8),0
         LR    15,9
@@L48    EQU   *
         L     12,0(,10)
* Function ffs_sync epilogue
         PDPEPIL
* Function ffs_sync literal pool
         DS    0F
         LTORG
* Function ffs_sync page table
         DS    0F
@@PGT4   EQU   *
         DC    A(@@PG4)
         DS    0F
* X-func ffs_unmount prologue
FFS@UNMO PDPPRLG CINDEX=5,FRAME=96,BASER=12,ENTRY=YES
         B     @@FEN5
         LTORG
@@FEN5   EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG5    EQU   *
         LR    11,1
         L     10,=A(@@PGT5)
* Function ffs_unmount code
         L     2,0(11)
         MVC   88(4,13),1380(2)
         LA    1,88(,13)
         L     15,=V(FREE)
         BALR  14,15
         MVC   88(4,13),1396(2)
         LA    1,88(,13)
         L     15,=V(FREE)
         BALR  14,15
         MVC   88(4,13),1400(2)
         LA    1,88(,13)
         L     15,=V(FREE)
         BALR  14,15
         MVC   88(4,13),1404(2)
         LA    1,88(,13)
         L     15,=V(FREE)
         BALR  14,15
         MVC   1380(4,2),=F'0'
         MVC   1396(4,2),=F'0'
         MVC   1400(4,2),=F'0'
         MVC   1404(4,2),=F'0'
* Function ffs_unmount epilogue
         PDPEPIL
* Function ffs_unmount literal pool
         DS    0F
         LTORG
* Function ffs_unmount page table
         DS    0F
@@PGT5   EQU   *
         DC    A(@@PG5)
         DS    0F
* X-func ffs_memsize prologue
FFS@MEMS PDPPRLG CINDEX=6,FRAME=88,BASER=12,ENTRY=YES
         B     @@FEN6
         LTORG
@@FEN6   EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG6    EQU   *
         LR    11,1
         L     10,=A(@@PGT6)
* Function ffs_memsize code
         SLR   2,2
         SLR   3,3
         L     5,0(11)
         L     4,1408(5)
         LR    15,4
         SLL   15,1
         AR    15,4
         SLL   15,2
         A     15,156(5)
         LR    3,4
         L     4,160(5)
         MR    2,4
         AR    15,3
         A     15,48(5)
         A     15,=F'1416'
* Function ffs_memsize epilogue
         PDPEPIL
* Function ffs_memsize literal pool
         DS    0F
         LTORG
* Function ffs_memsize page table
         DS    0F
@@PGT6   EQU   *
         DC    A(@@PG6)
         END
