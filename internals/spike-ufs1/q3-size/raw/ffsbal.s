         COPY  PDPTOP
         CSECT
* Program text area
         DS    0F
* Function blk_read,F2 prologue
@@F2     PDPPRLG CINDEX=0,FRAME=104,BASER=12,ENTRY=NO
         B     @@FEN0
         LTORG
@@FEN0   EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG0    EQU   *
         LR    11,1
         L     10,=A(@@PGT0)
* Function blk_read code
         L     2,0(11)
         MVC   88(4,13),1392(2)
         L     3,4(11)
         L     4,100(2)
         SLL   3,0(4)
         ST    3,92(13)
         MVC   96(4,13),8(11)
         MVC   100(4,13),12(11)
         L     2,1384(2)
         LA    1,88(,13)
         LA    15,0(2)
         BALR  14,15
         LA    2,5(0,0)
         LTR   15,15
         BNE   @@L3
         SLR   2,2
@@L3     EQU   *
         L     12,0(,10)
         LR    15,2
* Function blk_read epilogue
         PDPEPIL
* Function blk_read literal pool
         DS    0F
         LTORG
* Function blk_read page table
         DS    0F
@@PGT0   EQU   *
         DC    A(@@PG0)
         DS    0F
* Function blk_write,F3 prologue
@@F3     PDPPRLG CINDEX=1,FRAME=104,BASER=12,ENTRY=NO
         B     @@FEN1
         LTORG
@@FEN1   EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG1    EQU   *
         LR    11,1
         L     10,=A(@@PGT1)
* Function blk_write code
         L     2,0(11)
         MVC   88(4,13),1392(2)
         L     3,4(11)
         L     4,100(2)
         SLL   3,0(4)
         ST    3,92(13)
         MVC   96(4,13),8(11)
         MVC   100(4,13),12(11)
         L     2,1388(2)
         LA    1,88(,13)
         LA    15,0(2)
         BALR  14,15
         LA    2,5(0,0)
         LTR   15,15
         BNE   @@L6
         SLR   2,2
@@L6     EQU   *
         L     12,0(,10)
         LR    15,2
* Function blk_write epilogue
         PDPEPIL
* Function blk_write literal pool
         DS    0F
         LTORG
* Function blk_write page table
         DS    0F
@@PGT1   EQU   *
         DC    A(@@PG1)
         DS    0F
* Function blksize_of,F4 prologue
@@F4     PDPPRLG CINDEX=2,FRAME=88,BASER=12,ENTRY=NO
         B     @@FEN2
         LTORG
@@FEN2   EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG2    EQU   *
         LR    11,1
         L     10,=A(@@PGT2)
* Function blksize_of code
         L     3,4(11)
         L     2,8(11)
         L     15,0(11)
         LA    4,11(0,0)
         CLR   2,4
         BH    @@L9
         A     2,=F'1'
         L     4,80(15)
         SLL   2,0(4)
         CL    2,12(3)
         BH    @@L8
@@L9     EQU   *
         L     12,0(,10)
         L     15,48(15)
         B     @@L7
@@L8     EQU   *
         L     12,0(,10)
         L     2,72(15)
         X     2,=F'-1'
         N     2,12(3)
         A     2,52(15)
         BCTR  2,0
         L     15,52(15)
         LCR   3,15
         LR    15,2
         NR    15,3
@@L7     EQU   *
         L     12,0(,10)
* Function blksize_of epilogue
         PDPEPIL
* Function blksize_of literal pool
         DS    0F
         LTORG
* Function blksize_of page table
         DS    0F
@@PGT2   EQU   *
         DC    A(@@PG2)
         DS    0F
* Function grow_direct,F5 prologue
@@F5     PDPPRLG CINDEX=3,FRAME=136,BASER=12,ENTRY=NO
         B     @@FEN3
         LTORG
@@FEN3   EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG3    EQU   *
         LR    11,1
         L     10,=A(@@PGT3)
* Function grow_direct code
         L     4,0(11)
         L     8,8(11)
         L     7,12(11)
         LR    2,7
         SLL   2,2
         L     5,40(8,2)
         ST    4,88(13)
         MVC   92(4,13),4(11)
         ST    7,96(13)
         ST    7,100(13)
         LR    2,8
         A     2,=F'40'
         ST    2,104(13)
         LA    1,88(,13)
         L     15,=V(FFS@BLKP)
         BALR  14,15
         ST    4,88(13)
         ST    5,92(13)
         ST    15,96(13)
         MVC   100(4,13),16(11)
         MVC   104(4,13),20(11)
         LA    2,120(,13)
         ST    2,108(13)
         LA    2,124(,13)
         ST    2,112(13)
         LA    1,88(,13)
         L     15,=V(FFS@REAL)
         BALR  14,15
         LR    3,15
         LTR   15,15
         BNE   @@L10
         L     2,124(13)
         LTR   2,2
         BE    @@L12
         L     6,1404(4)
         SLR   3,3
         L     2,48(4)
         
*** MEMSET ***
         LR    14,6           => target (s)
         LR    15,2           => length (n)
         SLR   0,0             => source (NULL)
         LR    1,3            fill character
         SLL   1,24            move fill to high byte
         MVCL  14,0            Set target to fill character
         ST    4,88(13)
         ST    5,92(13)
         ST    6,96(13)
         MVC   100(4,13),16(11)
         LA    1,88(,13)
         L     15,=A(@@F2)
         BALR  14,15
         LR    3,15
         LTR   15,15
         BNE   @@L10
         ST    4,88(13)
         MVC   92(4,13),120(13)
         ST    6,96(13)
         MVC   100(4,13),20(11)
         LA    1,88(,13)
         L     15,=A(@@F3)
         BALR  14,15
         LR    3,15
         LTR   15,15
         BNE   @@L10
         ST    4,88(13)
         ST    5,92(13)
         MVC   96(4,13),16(11)
         LA    2,128(,13)
         ST    2,100(13)
         LA    1,88(,13)
         L     15,=V(FFS@BLKF)
         BALR  14,15
         L     2,128(13)
         LR    3,2
         LTR   2,2
         BNE   @@L10
@@L12    EQU   *
         L     12,0(,10)
         LR    2,7
         SLL   2,2
         L     3,120(13)
         ST    3,40(8,2)
         L     2,20(11)
         S     2,16(11)
         SRL   2,9
         A     2,104(8)
         ST    2,104(8)
         L     2,24(11)
         MVC   0(4,2),120(13)
         SLR   3,3
@@L10    EQU   *
         L     12,0(,10)
         LR    15,3
* Function grow_direct epilogue
         PDPEPIL
* Function grow_direct literal pool
         DS    0F
         LTORG
* Function grow_direct page table
         DS    0F
@@PGT3   EQU   *
         DC    A(@@PG3)
         DS    0F
* X-func ffs_balloc prologue
FFS@BALL PDPPRLG CINDEX=4,FRAME=224,BASER=12,ENTRY=YES
         B     @@FEN4
         LTORG
@@FEN4   EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG4    EQU   *
         LR    11,1
         L     10,=A(@@PGT4)
* Function ffs_balloc code
         SLR   8,8
         SLR   9,9
         ST    8,216(13)
         ST    9,4+216(13)
         ST    8,152(13)
         ST    9,4+152(13)
         ST    8,160(13)
         ST    9,4+160(13)
         ST    8,168(13)
         ST    9,4+168(13)
         ST    8,176(13)
         ST    9,4+176(13)
         ST    8,184(13)
         ST    9,4+184(13)
         ST    8,192(13)
         ST    9,4+192(13)
         ST    8,200(13)
         ST    9,4+200(13)
         L     3,16(11)
         MVC   144(4,13),0(11)
         L     2,0(11)
         L     15,116(2)
         MVC   148(4,13),48(2)
         L     4,20(11)
         MVC   0(4,4),=F'0'
         LTR   3,3
         BE    @@L19
         CL    3,148(13)
         BH    @@L19
         L     5,76(2)
         X     5,=F'-1'
         LR    2,5
         NR    2,3
         LTR   2,2
         BE    @@L18
@@L19    EQU   *
         L     12,0(,10)
         LA    2,22(0,0)
         L     14,=A(@@L17)
         BR    14
@@L18    EQU   *
         L     12,0(,10)
         L     4,12(11)
         LA    2,11(0,0)
         CLR   4,2
         BH    @@L20
         L     5,8(11)
         L     2,12(5)
         LTR   2,2
         BE    @@L21
         LR    4,2
         BCTR  4,0
         L     2,144(13)
         L     2,80(2)
         SRL   4,0(2)
         LA    5,11(0,0)
         CLR   4,5
         BH    @@L21
         CL    4,12(11)
         BNL   @@L21
         LR    2,4
         SLL   2,2
         L     5,8(11)
         L     2,40(5,2)
         LTR   2,2
         BE    @@L21
         MVC   88(4,13),0(11)
         ST    5,92(13)
         ST    4,96(13)
         LA    1,88(,13)
         L     15,=A(@@F4)
         BALR  14,15
         CL    15,148(13)
         BNL   @@L23
         MVC   88(4,13),0(11)
         MVC   92(4,13),4(11)
         MVC   96(4,13),8(11)
         ST    4,100(13)
         ST    15,104(13)
         MVC   108(4,13),148(13)
         LA    2,136(,13)
         ST    2,112(13)
         LA    1,88(,13)
         L     15,=A(@@F5)
         BALR  14,15
         LR    2,15
         LTR   15,15
         L     14,=A(@@L17)
         BNER  14
@@L23    EQU   *
         L     12,0(,10)
         LR    2,4
         A     2,=F'1'
         L     4,144(13)
         L     4,80(4)
         SLL   2,0(4)
         L     5,8(11)
         ST    2,12(5)
@@L21    EQU   *
         L     12,0(,10)
         L     2,12(11)
         SLL   2,2
         L     4,8(11)
         L     2,40(4,2)
         ST    2,136(13)
         LR    4,2
         LTR   2,2
         BE    @@L25
         L     2,12(11)
         A     2,=F'1'
         L     5,144(13)
         L     5,80(5)
         SLL   2,0(5)
         L     5,8(11)
         CL    2,12(5)
         BH    @@L26
         L     2,20(11)
         ST    4,0(2)
         SLR   2,2
         L     14,=A(@@L17)
         BR    14
@@L26    EQU   *
         L     12,0(,10)
         L     4,144(13)
         L     2,72(4)
         X     2,=F'-1'
         LR    15,2
         L     5,8(11)
         N     15,12(5)
         A     15,52(4)
         BCTR  15,0
         L     4,52(4)
         LCR   2,4
         NR    15,2
         CLR   3,15
         BH    @@L27
         L     5,20(11)
         MVC   0(4,5),136(13)
         SLR   2,2
         L     14,=A(@@L17)
         BR    14
@@L27    EQU   *
         L     12,0(,10)
         MVC   88(4,13),0(11)
         MVC   92(4,13),4(11)
         MVC   96(4,13),8(11)
         MVC   100(4,13),12(11)
         ST    15,104(13)
         ST    3,108(13)
         MVC   112(4,13),20(11)
         LA    1,88(,13)
         L     15,=A(@@F5)
         BALR  14,15
         LR    2,15
         L     14,=A(@@L17)
         BR    14
@@L25    EQU   *
         L     12,0(,10)
         L     2,12(11)
         A     2,=F'1'
         L     4,144(13)
         L     4,80(4)
         SLL   2,0(4)
         L     4,148(13)
         L     5,8(11)
         CL    2,12(5)
         BNH   @@L29
         LR    4,3
         L     2,144(13)
         A     4,52(2)
         BCTR  4,0
         L     3,52(2)
         LCR   2,3
         NR    4,2
@@L29    EQU   *
         L     12,0(,10)
         MVC   88(4,13),0(11)
         MVC   92(4,13),4(11)
         MVC   96(4,13),12(11)
         MVC   100(4,13),12(11)
         L     2,8(11)
         A     2,=F'40'
         ST    2,104(13)
         LA    1,88(,13)
         L     15,=V(FFS@BLKP)
         BALR  14,15
         MVC   88(4,13),0(11)
         ST    15,92(13)
         ST    4,96(13)
         LA    2,136(,13)
         ST    2,100(13)
         LA    1,88(,13)
         L     15,=V(FFS@ALLO)
         BALR  14,15
         LR    2,15
         LTR   15,15
         L     14,=A(@@L17)
         BNER  14
         L     2,12(11)
         SLL   2,2
         L     3,136(13)
         L     5,8(11)
         ST    3,40(5,2)
         LR    2,4
         SRL   2,9
         A     2,104(5)
         ST    2,104(5)
         L     4,20(11)
         MVC   0(4,4),136(13)
         SLR   2,2
         L     14,=A(@@L17)
         BR    14
@@L20    EQU   *
         L     12,0(,10)
         LA    2,22(0,0)
         CL    3,148(13)
         L     14,=A(@@L17)
         BNER  14
         L     3,12(11)
         A     3,=F'-12'
         CLR   3,15
         BNL   @@L32
         LA    7,1(0,0)
         SLR   8,8
         ST    3,120(13)
         B     @@L33
@@L32    EQU   *
         L     12,0(,10)
         SR    3,15
         LR    9,15
         MR    8,15
         CLR   3,9
         BNL   @@L34
         LA    7,2(0,0)
         LA    8,1(0,0)
         ST    3,216(13)
         SLR   2,2
         ST    2,220(13)
         CLR   15,3
         BH    @@L37
         LTR   15,15
         BL    @@L36
         CLR   15,8
         BE    @@L35
         L     4,216(13)
         L     5,4+216(13)
         SRDL  4,32
         DR    4,15
         ST    4,216(13)
         ST    5,4+216(13)
         B     @@L37
@@L35    EQU   *
         L     12,0(,10)
         L     5,216(13)
         ST    5,220(13)
         B     @@L37
@@L36    EQU   *
         L     12,0(,10)
         LA    2,1(0,0)
         ST    2,220(13)
@@L37    EQU   *
         L     12,0(,10)
         L     4,220(13)
         ST    4,120(13)
         ST    3,152(13)
         CLR   15,3
         BH    @@L40
         LTR   15,15
         BL    @@L39
         LA    2,1(0,0)
         CLR   15,2
         BE    @@L38
         L     4,152(13)
         L     5,4+152(13)
         SRDL  4,32
         DR    4,15
         ST    4,152(13)
         ST    5,4+152(13)
         B     @@L40
@@L38    EQU   *
         L     12,0(,10)
         SLR   5,5
         ST    5,152(13)
         B     @@L40
@@L39    EQU   *
         L     12,0(,10)
         L     3,152(13)
         SR    3,15
         ST    3,152(13)
@@L40    EQU   *
         L     12,0(,10)
         L     4,152(13)
         ST    4,124(13)
         B     @@L33
@@L34    EQU   *
         L     12,0(,10)
         ST    15,164(13)
         L     4,160(13)
         L     5,4+160(13)
         MR    4,15
         ST    4,160(13)
         ST    5,4+160(13)
         LR    2,5
         SR    3,5
         LR    6,3
         SLR   7,7
         CLR   5,3
         BH    @@L45
         LTR   5,5
         BL    @@L44
         LA    5,1(0,0)
         CLR   2,5
         BE    @@L43
         SRDL  6,32
         DR    6,2
         B     @@L45
@@L43    EQU   *
         L     12,0(,10)
         LR    7,3
         B     @@L45
@@L44    EQU   *
         L     12,0(,10)
         LA    7,1(0,0)
@@L45    EQU   *
         L     12,0(,10)
         LA    2,27(0,0)
         CLR   15,7
         L     14,=A(@@L17)
         BNHR  14
         LA    7,3(0,0)
         LA    8,2(0,0)
         ST    15,172(13)
         L     4,168(13)
         L     5,4+168(13)
         MR    4,15
         ST    4,168(13)
         ST    5,4+168(13)
         LR    2,5
         ST    3,176(13)
         SLR   4,4
         ST    4,180(13)
         CLR   2,3
         BH    @@L48
         LTR   2,2
         BL    @@L47
         LA    4,1(0,0)
         CLR   2,4
         BE    @@L46
         L     4,176(13)
         L     5,4+176(13)
         SRDL  4,32
         DR    4,2
         ST    4,176(13)
         ST    5,4+176(13)
         B     @@L48
@@L46    EQU   *
         L     12,0(,10)
         L     5,176(13)
         ST    5,180(13)
         B     @@L48
@@L47    EQU   *
         L     12,0(,10)
         LA    2,1(0,0)
         ST    2,180(13)
@@L48    EQU   *
         L     12,0(,10)
         L     4,180(13)
         ST    4,120(13)
         ST    3,184(13)
         SLR   2,2
         ST    2,188(13)
         CLR   15,3
         BH    @@L51
         LTR   15,15
         BL    @@L50
         LA    5,1(0,0)
         CLR   15,5
         BE    @@L49
         L     4,184(13)
         L     5,4+184(13)
         SRDL  4,32
         DR    4,15
         ST    4,184(13)
         ST    5,4+184(13)
         B     @@L51
@@L49    EQU   *
         L     12,0(,10)
         L     5,184(13)
         ST    5,188(13)
         B     @@L51
@@L50    EQU   *
         L     12,0(,10)
         LA    2,1(0,0)
         ST    2,188(13)
@@L51    EQU   *
         L     12,0(,10)
         L     4,188(13)
         ST    4,192(13)
         CLR   15,4
         BH    @@L54
         LTR   15,15
         BL    @@L53
         LA    2,1(0,0)
         CLR   15,2
         BE    @@L52
         L     4,192(13)
         L     5,4+192(13)
         SRDL  4,32
         DR    4,15
         ST    4,192(13)
         ST    5,4+192(13)
         B     @@L54
@@L52    EQU   *
         L     12,0(,10)
         SLR   5,5
         ST    5,192(13)
         B     @@L54
@@L53    EQU   *
         L     12,0(,10)
         L     4,192(13)
         SR    4,15
         ST    4,192(13)
@@L54    EQU   *
         L     12,0(,10)
         L     5,192(13)
         ST    5,124(13)
         ST    3,200(13)
         CLR   15,3
         BH    @@L57
         LTR   15,15
         BL    @@L56
         LA    4,1(0,0)
         CLR   15,4
         BE    @@L55
         L     4,200(13)
         L     5,4+200(13)
         SRDL  4,32
         DR    4,15
         ST    4,200(13)
         ST    5,4+200(13)
         B     @@L57
@@L55    EQU   *
         L     12,0(,10)
         SLR   5,5
         ST    5,200(13)
         B     @@L57
@@L56    EQU   *
         L     12,0(,10)
         L     3,200(13)
         SR    3,15
         ST    3,200(13)
@@L57    EQU   *
         L     12,0(,10)
         L     4,200(13)
         ST    4,128(13)
@@L33    EQU   *
         L     12,0(,10)
         L     5,0(11)
         L     6,1404(5)
         LR    2,8
         SLL   2,2
         L     3,8(11)
         L     2,88(3,2)
         ST    2,136(13)
         SLR   5,5
         LTR   2,2
         BNE   @@L58
         MVC   88(4,13),0(11)
         MVC   92(4,13),4(11)
         ST    5,96(13)
         ST    5,100(13)
         LR    2,3
         A     2,=F'88'
         ST    2,104(13)
         LA    1,88(,13)
         L     15,=V(FFS@BLKP)
         BALR  14,15
         MVC   88(4,13),0(11)
         ST    15,92(13)
         MVC   96(4,13),148(13)
         LA    2,136(,13)
         ST    2,100(13)
         LA    1,88(,13)
         L     15,=V(FFS@ALLO)
         BALR  14,15
         LR    2,15
         LTR   15,15
         L     14,=A(@@L17)
         BNER  14
         LR    2,8
         SLL   2,2
         L     5,136(13)
         L     4,8(11)
         ST    5,88(4,2)
         L     2,148(13)
         SRL   2,9
         A     2,104(4)
         ST    2,104(4)
         L     2,0(11)
         L     3,1404(2)
         SLR   2,2
         L     4,148(13)
         
*** MEMSET ***
         LR    14,3           => target (s)
         LR    15,4           => length (n)
         SLR   0,0             => source (NULL)
         LR    1,2            fill character
         SLL   1,24            move fill to high byte
         MVCL  14,0            Set target to fill character
         MVC   88(4,13),0(11)
         MVC   92(4,13),136(13)
         L     5,0(11)
         MVC   96(4,13),1404(5)
         MVC   100(4,13),148(13)
         LA    1,88(,13)
         L     15,=A(@@F3)
         BALR  14,15
         LR    2,15
         LTR   15,15
         BNE   @@L17
         B     @@L61
@@L78    EQU   *
         LR    2,15
         B     @@L17
@@L81    EQU   *
         LR    2,15
         B     @@L17
@@L82    EQU   *
         LR    2,15
         B     @@L17
@@L83    EQU   *
         LR    2,15
         B     @@L17
@@L61    EQU   *
         L     12,0(,10)
         LA    5,1(0,0)
@@L58    EQU   *
         L     12,0(,10)
         SLR   4,4
         CR    4,7
         BNL   @@L77
@@L75    EQU   *
         LTR   5,5
         BNE   @@L65
         MVC   88(4,13),0(11)
         MVC   92(4,13),136(13)
         L     2,0(11)
         MVC   96(4,13),1404(2)
         MVC   100(4,13),148(13)
         LA    1,88(,13)
         L     15,=A(@@F2)
         BALR  14,15
         LTR   15,15
         BNE   @@L78
@@L65    EQU   *
         L     12,0(,10)
         SLR   5,5
         LR    3,4
         SLL   3,2
         L     2,120(13,3)
         SLL   2,2
         L     2,0(2,6)
         ST    2,140(13)
         LR    2,7
         BCTR  2,0
         CLR   2,4
         BNE   @@L66
         L     2,140(13)
         LTR   2,2
         BNE   @@L67
         MVC   88(4,13),0(11)
         MVC   92(4,13),4(11)
         MVC   96(4,13),12(11)
         L     3,120(13,3)
         ST    3,100(13)
         ST    6,104(13)
         LA    1,88(,13)
         L     15,=V(FFS@BLKP)
         BALR  14,15
         MVC   88(4,13),0(11)
         ST    15,92(13)
         MVC   96(4,13),148(13)
         LA    2,140(,13)
         ST    2,100(13)
         LA    1,88(,13)
         L     15,=V(FFS@ALLO)
         BALR  14,15
         LR    2,15
         LTR   15,15
         BNE   @@L17
         LR    2,4
         SLL   2,2
         L     2,120(13,2)
         SLL   2,2
         L     3,140(13)
         ST    3,0(2,6)
         L     2,148(13)
         SRL   2,9
         L     4,8(11)
         A     2,104(4)
         ST    2,104(4)
         MVC   88(4,13),0(11)
         MVC   92(4,13),136(13)
         L     5,0(11)
         MVC   96(4,13),1404(5)
         MVC   100(4,13),148(13)
         LA    1,88(,13)
         L     15,=A(@@F3)
         BALR  14,15
         LR    2,15
         LTR   15,15
         BNE   @@L17
@@L67    EQU   *
         L     12,0(,10)
         L     2,20(11)
         MVC   0(4,2),140(13)
         SLR   2,2
         B     @@L17
@@L66    EQU   *
         L     12,0(,10)
         L     2,140(13)
         LTR   2,2
         BNE   @@L70
         MVC   88(4,13),0(11)
         MVC   92(4,13),4(11)
         ST    2,96(13)
         LR    2,4
         SLL   2,2
         L     2,120(13,2)
         ST    2,100(13)
         ST    6,104(13)
         LA    1,88(,13)
         L     15,=V(FFS@BLKP)
         BALR  14,15
         MVC   88(4,13),0(11)
         ST    15,92(13)
         MVC   96(4,13),148(13)
         LA    2,140(,13)
         ST    2,100(13)
         LA    1,88(,13)
         L     15,=V(FFS@ALLO)
         BALR  14,15
         LTR   15,15
         BNE   @@L81
         LR    2,4
         SLL   2,2
         L     2,120(13,2)
         SLL   2,2
         L     3,140(13)
         ST    3,0(2,6)
         L     2,148(13)
         SRL   2,9
         L     5,8(11)
         A     2,104(5)
         ST    2,104(5)
         MVC   88(4,13),0(11)
         MVC   92(4,13),136(13)
         L     2,0(11)
         MVC   96(4,13),1404(2)
         MVC   100(4,13),148(13)
         LA    1,88(,13)
         L     15,=A(@@F3)
         BALR  14,15
         LTR   15,15
         BNE   @@L82
         L     3,1404(2)
         SLR   2,2
         L     5,148(13)
         
*** MEMSET ***
         LR    14,3           => target (s)
         LR    15,5           => length (n)
         SLR   0,0             => source (NULL)
         LR    1,2            fill character
         SLL   1,24            move fill to high byte
         MVCL  14,0            Set target to fill character
         MVC   88(4,13),0(11)
         MVC   92(4,13),140(13)
         L     2,0(11)
         MVC   96(4,13),1404(2)
         MVC   100(4,13),148(13)
         LA    1,88(,13)
         L     15,=A(@@F3)
         BALR  14,15
         LTR   15,15
         BNE   @@L83
         LA    5,1(0,0)
@@L70    EQU   *
         L     12,0(,10)
         MVC   136(4,13),140(13)
         A     4,=F'1'
         CR    4,7
         BL    @@L75
@@L77    EQU   *
         L     12,0(,10)
         LA    2,117(0,0)
@@L17    EQU   *
         L     12,0(,10)
         LR    15,2
* Function ffs_balloc epilogue
         PDPEPIL
* Function ffs_balloc literal pool
         DS    0F
         LTORG
* Function ffs_balloc page table
         DS    0F
@@PGT4   EQU   *
         DC    A(@@PG4)
         DS    0F
* Function free_tree,F6 prologue
@@F6     PDPPRLG CINDEX=5,FRAME=144,BASER=12,ENTRY=NO
         B     @@FEN5
         LTORG
@@FEN5   EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG5    EQU   *
         LR    11,1
         L     10,=A(@@PGT5)
* Function free_tree code
         L     8,0(11)
         L     5,116(8)
         L     9,48(8)
         L     6,1404(8)
         SLR   7,7
         MVC   104(4,13),4(11)
         ST    7,120(13)
@@L102   EQU   *
         ST    8,88(13)
         LR    2,7
         SLL   2,2
         L     2,104(13,2)
         ST    2,92(13)
         MVC   96(4,13),1404(8)
         ST    9,100(13)
         LA    1,88(,13)
         L     15,=A(@@F2)
         BALR  14,15
         LTR   15,15
         BNE   @@L84
         LR    2,7
         SLL   2,2
         L     4,120(13,2)
         CLR   4,5
         BNL   @@L89
         LR    2,4
         SLL   2,2
         L     2,0(2,6)
         LTR   2,2
         BNE   @@L89
@@L91    EQU   *
         A     4,=F'1'
         CLR   4,5
         BNL   @@L89
         LR    2,4
         SLL   2,2
         L     2,0(2,6)
         LTR   2,2
         BE    @@L91
@@L89    EQU   *
         L     12,0(,10)
         CLR   4,5
         BNE   @@L92
         ST    8,88(13)
         LR    2,7
         SLL   2,2
         L     2,104(13,2)
         ST    2,92(13)
         ST    9,96(13)
         LA    2,136(,13)
         ST    2,100(13)
         LA    1,88(,13)
         L     15,=V(FFS@BLKF)
         BALR  14,15
         L     15,136(13)
         LTR   15,15
         BNE   @@L84
         BCTR  7,0
         B     @@L85
@@L92    EQU   *
         L     12,0(,10)
         LR    2,7
         SLL   2,2
         LR    3,4
         A     3,=F'1'
         ST    3,120(13,2)
         L     2,8(11)
         BCTR  2,0
         CLR   2,7
         BNE   @@L94
         CLR   4,5
         BNL   @@L107
@@L100   EQU   *
         LR    3,4
         SLL   3,2
         L     2,0(3,6)
         LTR   2,2
         BE    @@L97
         ST    8,88(13)
         L     3,0(3,6)
         ST    3,92(13)
         ST    9,96(13)
         LA    2,136(,13)
         ST    2,100(13)
         LA    1,88(,13)
         L     15,=V(FFS@BLKF)
         BALR  14,15
         L     15,136(13)
         LTR   15,15
         BNE   @@L84
@@L97    EQU   *
         L     12,0(,10)
         A     4,=F'1'
         CLR   4,5
         BL    @@L100
@@L107   EQU   *
         L     12,0(,10)
         LR    2,7
         SLL   2,2
         ST    5,120(13,2)
         B     @@L85
@@L94    EQU   *
         L     12,0(,10)
         LR    2,7
         SLL   2,2
         LA    3,104(,13)
         AR    2,3
         LR    3,4
         SLL   3,2
         L     3,0(3,6)
         ST    3,4(2)
         MVC   20(4,2),=F'0'
         A     7,=F'1'
@@L85    EQU   *
         L     12,0(,10)
         LTR   7,7
         BNL   @@L102
         SLR   15,15
@@L84    EQU   *
         L     12,0(,10)
* Function free_tree epilogue
         PDPEPIL
* Function free_tree literal pool
         DS    0F
         LTORG
* Function free_tree page table
         DS    0F
@@PGT5   EQU   *
         DC    A(@@PG5)
         DS    0F
* X-func ffs_free_all prologue
FFS@FREE PDPPRLG CINDEX=6,FRAME=112,BASER=12,ENTRY=YES
         B     @@FEN6
         LTORG
@@FEN6   EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG6    EQU   *
         LR    11,1
         L     10,=A(@@PGT6)
* Function ffs_free_all code
         L     6,0(11)
         L     5,8(11)
         LA    4,2(0,0)
@@L114   EQU   *
         LR    2,4
         SLL   2,2
         AR    2,5
         LR    3,2
         A     3,=F'88'
         L     2,0(3)
         LTR   2,2
         BE    @@L111
         ST    6,88(13)
         MVC   92(4,13),0(3)
         LR    2,4
         A     2,=F'1'
         ST    2,96(13)
         LA    1,88(,13)
         L     15,=A(@@F6)
         BALR  14,15
         LTR   15,15
         BNE   @@L108
         LR    2,4
         SLL   2,2
         SLR   3,3
         ST    3,88(5,2)
@@L111   EQU   *
         L     12,0(,10)
         BCTR  4,0
         LTR   4,4
         BNL   @@L114
         SLR   4,4
@@L120   EQU   *
         LR    2,4
         SLL   2,2
         AR    2,5
         LR    3,2
         A     3,=F'40'
         L     2,0(3)
         LTR   2,2
         BE    @@L117
         ST    6,88(13)
         ST    5,92(13)
         ST    4,96(13)
         LA    1,88(,13)
         L     15,=A(@@F4)
         BALR  14,15
         ST    6,88(13)
         MVC   92(4,13),0(3)
         ST    15,96(13)
         LA    2,104(,13)
         ST    2,100(13)
         LA    1,88(,13)
         L     15,=V(FFS@BLKF)
         BALR  14,15
         L     15,104(13)
         LTR   15,15
         BNE   @@L108
         LR    2,4
         SLL   2,2
         SLR   3,3
         ST    3,40(5,2)
@@L117   EQU   *
         L     12,0(,10)
         A     4,=F'1'
         LA    2,11(0,0)
         CLR   4,2
         BNH   @@L120
         MVC   104(4,5),=F'0'
         MVC   12(4,5),=F'0'
         MVC   8(4,5),=F'0'
         SLR   15,15
@@L108   EQU   *
         L     12,0(,10)
* Function ffs_free_all epilogue
         PDPEPIL
* Function ffs_free_all literal pool
         DS    0F
         LTORG
* Function ffs_free_all page table
         DS    0F
@@PGT6   EQU   *
         DC    A(@@PG6)
         END
