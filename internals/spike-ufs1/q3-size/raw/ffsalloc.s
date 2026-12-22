         COPY  PDPTOP
         CSECT
* Program text area
         DS    0F
* Function blkbits,F2 prologue
@@F2     PDPPRLG CINDEX=0,FRAME=88,BASER=12,ENTRY=NO
         B     @@FEN0
         LTORG
@@FEN0   EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG0    EQU   *
         LR    11,1
         L     10,=A(@@PGT0)
* Function blkbits code
         L     3,0(11)
         L     7,4(11)
         L     6,8(11)
         SLR   15,15
         LR    4,15
         L     2,56(3)
         LTR   2,2
         BNH   @@L8
         LR    5,2
@@L6     EQU   *
         LR    2,6
         AR    2,4
         LR    3,2
         SRL   3,3
         SLR   8,8
         IC    8,0(7,3)
         LR    3,8
         N     2,=F'7'
         SRA   3,0(2)
         N     3,=F'1'
         LTR   3,3
         BE    @@L4
         LA    2,1(0,0)
         SLL   2,0(4)
         OR    15,2
@@L4     EQU   *
         L     12,0(,10)
         A     4,=F'1'
         CLR   5,4
         BH    @@L6
@@L8     EQU   *
         L     12,0(,10)
* Function blkbits epilogue
         PDPEPIL
* Function blkbits literal pool
         DS    0F
         LTORG
* Function blkbits page table
         DS    0F
@@PGT0   EQU   *
         DC    A(@@PG0)
         DS    0F
* Function runmask,F3 prologue
@@F3     PDPPRLG CINDEX=1,FRAME=88,BASER=12,ENTRY=NO
         B     @@FEN1
         LTORG
@@FEN1   EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG1    EQU   *
         LR    11,1
         L     10,=A(@@PGT1)
* Function runmask code
         L     5,0(11)
         L     6,4(11)
         SLR   15,15
         LR    3,15
         CLR   15,5
         BNL   @@L18
@@L16    EQU   *
         LA    2,1(0,0)
         SLL   2,0(3)
         NR    2,6
         LTR   2,2
         BNE   @@L12
         A     3,=F'1'
         B     @@L10
@@L12    EQU   *
         L     12,0(,10)
         SLR   4,4
         CLR   3,5
         BNL   @@L14
         LA    2,1(0,0)
         SLL   2,0(3)
         NR    2,6
         LTR   2,2
         BE    @@L14
@@L15    EQU   *
         A     4,=F'1'
         A     3,=F'1'
         CLR   3,5
         BNL   @@L14
         LA    2,1(0,0)
         SLL   2,0(3)
         NR    2,6
         LTR   2,2
         BNE   @@L15
@@L14    EQU   *
         L     12,0(,10)
         LA    2,1(0,0)
         SLL   2,0(4)
         OR    15,2
@@L10    EQU   *
         L     12,0(,10)
         CLR   3,5
         BL    @@L16
@@L18    EQU   *
         L     12,0(,10)
* Function runmask epilogue
         PDPEPIL
* Function runmask literal pool
         DS    0F
         LTORG
* Function runmask page table
         DS    0F
@@PGT1   EQU   *
         DC    A(@@PG1)
         DS    0F
* X-func ffs_fragacct prologue
FFS@FRAG PDPPRLG CINDEX=2,FRAME=88,BASER=12,ENTRY=YES
         B     @@FEN2
         LTORG
@@FEN2   EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG2    EQU   *
         LR    11,1
         L     10,=A(@@PGT2)
* Function ffs_fragacct code
         L     6,8(11)
         L     7,12(11)
         L     2,0(11)
         L     4,56(2)
         L     5,4(11)
         SLR   15,15
         CLR   15,4
         BNL   @@L30
@@L28    EQU   *
         LA    2,1(0,0)
         SLL   2,0(15)
         NR    2,5
         LTR   2,2
         BNE   @@L23
         A     15,=F'1'
         B     @@L21
@@L23    EQU   *
         L     12,0(,10)
         SLR   3,3
         CLR   15,4
         BNL   @@L25
         LA    2,1(0,0)
         SLL   2,0(15)
         NR    2,5
         LTR   2,2
         BE    @@L25
@@L26    EQU   *
         A     3,=F'1'
         A     15,=F'1'
         CLR   15,4
         BNL   @@L25
         LA    2,1(0,0)
         SLL   2,0(15)
         NR    2,5
         LTR   2,2
         BNE   @@L26
@@L25    EQU   *
         L     12,0(,10)
         CLR   3,4
         BNL   @@L21
         SLL   3,2
         LR    2,7
         A     2,0(3,6)
         ST    2,0(3,6)
@@L21    EQU   *
         L     12,0(,10)
         CLR   15,4
         BL    @@L28
@@L30    EQU   *
         L     12,0(,10)
* Function ffs_fragacct epilogue
         PDPEPIL
* Function ffs_fragacct literal pool
         DS    0F
         LTORG
* Function ffs_fragacct page table
         DS    0F
@@PGT2   EQU   *
         DC    A(@@PG2)
         DS    0F
* Function isblock,F4 prologue
@@F4     PDPPRLG CINDEX=3,FRAME=104,BASER=12,ENTRY=NO
         B     @@FEN3
         LTORG
@@FEN3   EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG3    EQU   *
         LR    11,1
         L     10,=A(@@PGT3)
* Function isblock code
         L     3,0(11)
         SLR   4,4
         ST    3,88(13)
         MVC   92(4,13),4(11)
         L     2,8(11)
         L     5,96(3)
         SLL   2,0(5)
         ST    2,96(13)
         LA    1,88(,13)
         L     15,=A(@@F2)
         BALR  14,15
         LA    2,1(0,0)
         L     3,56(3)
         SLL   2,0(3)
         BCTR  2,0
         CLR   15,2
         BNE   @@L33
         LA    4,1(0,0)
@@L33    EQU   *
         L     12,0(,10)
         LR    15,4
* Function isblock epilogue
         PDPEPIL
* Function isblock literal pool
         DS    0F
         LTORG
* Function isblock page table
         DS    0F
@@PGT3   EQU   *
         DC    A(@@PG3)
         DS    0F
* Function setblock,F5 prologue
@@F5     PDPPRLG CINDEX=4,FRAME=88,BASER=12,ENTRY=NO
         B     @@FEN4
         LTORG
@@FEN4   EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG4    EQU   *
         LR    11,1
         L     10,=A(@@PGT4)
* Function setblock code
         L     5,0(11)
         L     7,4(11)
         L     6,8(11)
         L     2,96(5)
         SLL   6,0(2)
         SLR   15,15
         L     2,56(5)
         LTR   2,2
         BNH   @@L40
@@L38    EQU   *
         LR    3,6
         AR    3,15
         LR    4,3
         SRL   4,3
         N     3,=F'7'
         LA    2,1(0,0)
         SLL   2,0(3)
         IC    3,0(7,4)
         OR    2,3
         STC   2,0(7,4)
         A     15,=F'1'
         L     2,56(5)
         CLR   2,15
         BH    @@L38
@@L40    EQU   *
         L     12,0(,10)
* Function setblock epilogue
         PDPEPIL
* Function setblock literal pool
         DS    0F
         LTORG
* Function setblock page table
         DS    0F
@@PGT4   EQU   *
         DC    A(@@PG4)
         DS    0F
* Function clrblock,F6 prologue
@@F6     PDPPRLG CINDEX=5,FRAME=88,BASER=12,ENTRY=NO
         B     @@FEN5
         LTORG
@@FEN5   EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG5    EQU   *
         LR    11,1
         L     10,=A(@@PGT5)
* Function clrblock code
         L     5,0(11)
         L     7,4(11)
         L     6,8(11)
         L     2,96(5)
         SLL   6,0(2)
         SLR   15,15
         L     2,56(5)
         LTR   2,2
         BNH   @@L47
@@L45    EQU   *
         LR    3,6
         AR    3,15
         LR    4,3
         SRL   4,3
         N     3,=F'7'
         LA    2,1(0,0)
         SLL   2,0(3)
         X     2,=F'-1'
         IC    3,0(7,4)
         NR    2,3
         STC   2,0(7,4)
         A     15,=F'1'
         L     2,56(5)
         CLR   2,15
         BH    @@L45
@@L47    EQU   *
         L     12,0(,10)
* Function clrblock epilogue
         PDPEPIL
* Function clrblock literal pool
         DS    0F
         LTORG
* Function clrblock page table
         DS    0F
@@PGT5   EQU   *
         DC    A(@@PG5)
         DS    0F
* Function count_blk,F7 prologue
@@F7     PDPPRLG CINDEX=6,FRAME=88,BASER=12,ENTRY=NO
         B     @@FEN6
         LTORG
@@FEN6   EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG6    EQU   *
         LR    11,1
         L     10,=A(@@PGT6)
* Function count_blk code
         L     4,0(11)
         L     5,4(11)
         L     3,8(11)
         LR    2,3
         A     2,28(5)
         ST    2,28(5)
         LR    2,3
         A     2,196(4)
         ST    2,196(4)
         L     4,1380(4)
         L     2,12(5)
         SLL   2,4
         A     3,4(2,4)
         ST    3,4(2,4)
* Function count_blk epilogue
         PDPEPIL
* Function count_blk literal pool
         DS    0F
         LTORG
* Function count_blk page table
         DS    0F
@@PGT6   EQU   *
         DC    A(@@PG6)
         DS    0F
* Function count_frag,F8 prologue
@@F8     PDPPRLG CINDEX=7,FRAME=88,BASER=12,ENTRY=NO
         B     @@FEN7
         LTORG
@@FEN7   EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG7    EQU   *
         LR    11,1
         L     10,=A(@@PGT7)
* Function count_frag code
         L     4,0(11)
         L     5,4(11)
         L     3,8(11)
         LR    2,3
         A     2,36(5)
         ST    2,36(5)
         LR    2,3
         A     2,204(4)
         ST    2,204(4)
         L     4,1380(4)
         L     2,12(5)
         SLL   2,4
         A     3,12(2,4)
         ST    3,12(2,4)
* Function count_frag epilogue
         PDPEPIL
* Function count_frag literal pool
         DS    0F
         LTORG
* Function count_frag page table
         DS    0F
@@PGT7   EQU   *
         DC    A(@@PG7)
         DS    0F
* Function count_cyl,F9 prologue
@@F9     PDPPRLG CINDEX=8,FRAME=88,BASER=12,ENTRY=NO
         B     @@FEN8
         LTORG
@@FEN8   EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG8    EQU   *
         LR    11,1
         L     10,=A(@@PGT8)
* Function count_cyl code
         L     2,0(11)
         L     15,4(11)
         L     6,12(11)
         L     4,8(11)
         L     3,100(2)
         SLL   4,0(3)
         L     2,172(2)
         SLR   5,5
         CLR   2,4
         BH    @@L53
         LTR   2,2
         BL    @@L52
         LA    3,1(0,0)
         CLR   2,3
         BE    @@L51
         SRDL  4,32
         DR    4,2
         B     @@L53
@@L51    EQU   *
         L     12,0(,10)
         LR    5,4
         B     @@L53
@@L52    EQU   *
         L     12,0(,10)
         LA    5,1(0,0)
@@L53    EQU   *
         L     12,0(,10)
         LR    3,5
         LR    4,5
         AR    4,5
         A     4,88(15)
         AR    4,15
         LR    2,6
         SLL   2,16
         SRA   2,16
         AH    2,0(4)
         STH   2,0(4)
         SLL   3,2
         A     3,84(15)
         AR    3,15
         LR    2,6
         A     2,0(3)
         ST    2,0(3)
* Function count_cyl epilogue
         PDPEPIL
* Function count_cyl literal pool
         DS    0F
         LTORG
* Function count_cyl page table
         DS    0F
@@PGT8   EQU   *
         DC    A(@@PG8)
         DS    0F
* Function ffs_mapsearch,F10 prologue
@@F10    PDPPRLG CINDEX=9,FRAME=120,BASER=12,ENTRY=NO
         B     @@FEN9
         LTORG
@@FEN9   EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG9    EQU   *
         LR    11,1
         L     10,=A(@@PGT9)
* Function ffs_mapsearch code
         SLR   2,2
         SLR   3,3
         L     5,8(11)
         L     4,0(11)
         L     6,4(11)
         A     6,96(6)
         ST    6,104(13)
         L     8,188(4)
         L     7,96(4)
         SRL   8,0(7)
         LTR   5,5
         BE    @@L55
         LR    2,5
         L     5,188(4)
         CLR   5,2
         BH    @@L56
         LTR   5,5
         BL    @@L58
         LA    6,1(0,0)
         CLR   5,6
         BE    @@L57
         SRDL  2,32
         DR    2,5
         B     @@L56
@@L57    EQU   *
         L     12,0(,10)
         SLR   2,2
         B     @@L56
@@L58    EQU   *
         L     12,0(,10)
         SR    2,5
         B     @@L56
@@L80    EQU   *
         LR    2,5
         L     7,96(4)
         SLL   2,0(7)
         L     3,4(11)
         ST    2,44(3)
         LR    2,5
         L     4,96(4)
         SLL   2,0(4)
         AR    15,2
         B     @@L54
@@L55    EQU   *
         L     12,0(,10)
         L     6,4(11)
         L     2,44(6)
@@L56    EQU   *
         L     12,0(,10)
         L     7,96(4)
         SRL   2,0(7)
         CLR   2,8
         BL    @@L60
         SLR   2,2
@@L60    EQU   *
         L     12,0(,10)
         SLR   9,9
         LR    5,2
         CLR   9,8
         BNL   @@L78
         LA    3,1(0,0)
         L     2,12(11)
         SLL   3,0(2)
         ST    3,112(13)
@@L76    EQU   *
         CLR   5,8
         BNE   @@L64
         SLR   5,5
@@L64    EQU   *
         L     12,0(,10)
         ST    4,88(13)
         MVC   92(4,13),104(13)
         LR    2,5
         L     6,96(4)
         SLL   2,0(6)
         ST    2,96(13)
         LA    1,88(,13)
         L     15,=A(@@F2)
         BALR  14,15
         LR    6,15
         L     2,56(4)
         CL    2,12(11)
         BNE   @@L65
         LA    2,1(0,0)
         L     7,56(4)
         SLL   2,0(7)
         BCTR  2,0
         CLR   2,15
         BNE   @@L63
         LR    15,5
         L     4,96(4)
         SLL   15,0(4)
         B     @@L54
@@L65    EQU   *
         L     12,0(,10)
         MVC   88(4,13),56(4)
         ST    15,92(13)
         LA    1,88(,13)
         L     15,=A(@@F3)
         BALR  14,15
         LA    2,1(0,0)
         L     3,12(11)
         SLL   2,0(3)
         NR    15,2
         LTR   15,15
         BE    @@L63
         SLR   15,15
         CL    3,56(4)
         BH    @@L63
         L     7,112(13)
         BCTR  7,0
         ST    7,108(13)
@@L75    EQU   *
         L     3,108(13)
         SLL   3,0(15)
         SLR   7,7
         LR    2,6
         NR    2,3
         CLR   2,3
         BNE   @@L70
         LTR   15,15
         BE    @@L72
         LR    2,15
         BCTR  2,0
         LA    7,1(0,0)
         SLL   7,0(2)
@@L72    EQU   *
         L     12,0(,10)
         L     3,12(11)
         AR    3,15
         CL    3,56(4)
         BNL   @@L73
         LA    2,1(0,0)
         SLL   2,0(3)
         OR    7,2
@@L73    EQU   *
         L     12,0(,10)
         LR    2,6
         NR    2,7
         LTR   2,2
         BE    @@L80
@@L70    EQU   *
         L     12,0(,10)
         A     15,=F'1'
         L     2,12(11)
         AR    2,15
         CL    2,56(4)
         BNH   @@L75
@@L63    EQU   *
         L     12,0(,10)
         A     9,=F'1'
         A     5,=F'1'
         CLR   9,8
         BL    @@L76
@@L78    EQU   *
         L     12,0(,10)
         L     15,=F'-1'
@@L54    EQU   *
         L     12,0(,10)
* Function ffs_mapsearch epilogue
         PDPEPIL
* Function ffs_mapsearch literal pool
         DS    0F
         LTORG
* Function ffs_mapsearch page table
         DS    0F
@@PGT9   EQU   *
         DC    A(@@PG9)
         DS    0F
* Function ffs_alloccgblk,F11 prologue
@@F11    PDPPRLG CINDEX=10,FRAME=128,BASER=12,ENTRY=NO
         B     @@FEN10
         LTORG
@@FEN10  EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG10   EQU   *
         LR    11,1
         L     10,=A(@@PGT10)
* Function ffs_alloccgblk code
         SLR   4,4
         SLR   5,5
         ST    4,112(13)
         ST    5,4+112(13)
         LR    8,4
         LR    9,5
         ST    4,120(13)
         ST    5,4+120(13)
         L     7,4(11)
         L     3,8(11)
         L     6,0(11)
         LR    2,7
         A     2,96(7)
         ST    2,104(13)
         L     2,28(7)
         LR    15,2
         LTR   2,2
         BE    @@L81
         LTR   3,3
         BE    @@L84
         LR    4,3
         L     2,188(6)
         SLR   5,5
         CLR   2,3
         BH    @@L87
         LTR   2,2
         BL    @@L86
         LA    15,1(0,0)
         CLR   2,15
         BE    @@L85
         SRDL  4,32
         DR    4,2
         B     @@L87
@@L85    EQU   *
         L     12,0(,10)
         LR    5,3
         B     @@L87
@@L86    EQU   *
         L     12,0(,10)
         LA    5,1(0,0)
@@L87    EQU   *
         L     12,0(,10)
         CL    5,12(7)
         BE    @@L83
@@L84    EQU   *
         L     12,0(,10)
         L     3,40(7)
         B     @@L88
@@L83    EQU   *
         L     12,0(,10)
         L     4,56(6)
         LCR   2,4
         NR    2,3
         ST    2,112(13)
         L     2,188(6)
         L     5,112(13)
         CLR   2,5
         BH    @@L91
         LTR   2,2
         BL    @@L90
         LA    15,1(0,0)
         CLR   2,15
         BE    @@L89
         L     4,112(13)
         L     5,4+112(13)
         SRDL  4,32
         DR    4,2
         ST    4,112(13)
         ST    5,4+112(13)
         B     @@L91
@@L89    EQU   *
         L     12,0(,10)
         SLR   5,5
         ST    5,112(13)
         B     @@L91
@@L90    EQU   *
         L     12,0(,10)
         L     15,112(13)
         SR    15,2
         ST    15,112(13)
@@L91    EQU   *
         L     12,0(,10)
         L     3,112(13)
         ST    6,88(13)
         MVC   92(4,13),104(13)
         LR    2,3
         L     4,96(6)
         SRL   2,0(4)
         ST    2,96(13)
         LA    1,88(,13)
         L     15,=A(@@F4)
         BALR  14,15
         LR    4,3
         LTR   15,15
         BNE   @@L93
@@L88    EQU   *
         L     12,0(,10)
         MVC   88(4,13),0(11)
         ST    7,92(13)
         L     9,188(6)
         L     5,12(7)
         MR    8,5
         LR    2,3
         AR    2,9
         ST    2,96(13)
         MVC   100(4,13),56(6)
         LA    1,88(,13)
         L     15,=A(@@F10)
         BALR  14,15
         LR    4,15
         SLR   15,15
         LTR   4,4
         BL    @@L81
         ST    4,40(7)
@@L93    EQU   *
         L     12,0(,10)
         ST    6,88(13)
         MVC   92(4,13),104(13)
         LR    2,4
         L     15,96(6)
         SRL   2,0(15)
         ST    2,96(13)
         LA    1,88(,13)
         L     15,=A(@@F6)
         BALR  14,15
         MVC   88(4,13),0(11)
         ST    7,92(13)
         MVC   96(4,13),=F'-1'
         LA    1,88(,13)
         L     15,=A(@@F7)
         BALR  14,15
         MVC   88(4,13),0(11)
         ST    7,92(13)
         ST    4,96(13)
         MVC   100(4,13),=F'-1'
         LA    1,88(,13)
         L     15,=A(@@F9)
         BALR  14,15
         MVI   208(6),1
         L     6,188(6)
         ST    6,124(13)
         L     2,120(13)
         L     3,4+120(13)
         L     7,12(7)
         MR    2,7
         ST    2,120(13)
         ST    3,4+120(13)
         L     15,124(13)
         AR    15,4
@@L81    EQU   *
         L     12,0(,10)
* Function ffs_alloccgblk epilogue
         PDPEPIL
* Function ffs_alloccgblk literal pool
         DS    0F
         LTORG
* Function ffs_alloccgblk page table
         DS    0F
@@PGT10  EQU   *
         DC    A(@@PG10)
         DS    0F
* Function ffs_alloccg,F12 prologue
@@F12    PDPPRLG CINDEX=11,FRAME=128,BASER=12,ENTRY=NO
         B     @@FEN11
         LTORG
@@FEN11  EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG11   EQU   *
         LR    11,1
         L     10,=A(@@PGT11)
* Function ffs_alloccg code
         SLR   2,2
         SLR   3,3
         ST    2,112(13)
         ST    3,4+112(13)
         ST    2,120(13)
         ST    3,4+120(13)
         L     9,8(11)
         L     4,12(11)
         L     7,0(11)
         L     3,1380(7)
         L     2,4(11)
         SLL   2,4
         L     15,4(2,3)
         LTR   15,15
         BNE   @@L96
         L     2,48(7)
         CLR   2,4
         BE    @@L95
@@L96    EQU   *
         L     12,0(,10)
         MVC   88(4,13),0(11)
         MVC   92(4,13),4(11)
         MVC   96(4,13),=F'0'
         LA    2,104(,13)
         ST    2,100(13)
         LA    1,88(,13)
         L     15,=V(FFS@CGGE)
         BALR  14,15
         LR    6,15
         LTR   6,6
         BE    @@L95
         L     15,28(6)
         LTR   15,15
         BNE   @@L98
         L     2,48(7)
         CLR   2,4
         BE    @@L95
@@L98    EQU   *
         L     12,0(,10)
         LR    3,6
         A     3,96(6)
         ST    3,108(13)
         L     2,48(7)
         CLR   2,4
         BNE   @@L99
         MVC   88(4,13),0(11)
         ST    6,92(13)
         ST    9,96(13)
         LA    1,88(,13)
         L     15,=A(@@F11)
         BALR  14,15
         LR    5,15
         LTR   15,15
         BE    @@L100
         MVC   88(4,13),0(11)
         ST    6,92(13)
         LA    1,88(,13)
         L     15,=V(FFS@CGMO)
         BALR  14,15
@@L100   EQU   *
         L     12,0(,10)
         LR    15,5
         B     @@L95
@@L99    EQU   *
         L     12,0(,10)
         LR    8,4
         L     2,84(7)
         SRL   8,0(2)
         LR    5,8
         L     2,56(7)
         LR    3,2
         CLR   2,8
         BNH   @@L102
         LA    4,52(0,0)
@@L105   EQU   *
         LR    2,5
         SLL   2,2
         AR    2,6
         L     2,0(4,2)
         LTR   2,2
         BNE   @@L102
         A     5,=F'1'
         CLR   3,5
         BH    @@L105
@@L102   EQU   *
         L     12,0(,10)
         L     2,56(7)
         CLR   2,5
         BNE   @@L106
         L     2,28(6)
         LR    15,2
         LTR   2,2
         BE    @@L95
         MVC   88(4,13),0(11)
         ST    6,92(13)
         ST    9,96(13)
         LA    1,88(,13)
         L     15,=A(@@F11)
         BALR  14,15
         LR    5,15
         LTR   5,5
         BE    @@L95
         ST    5,112(13)
         L     4,188(7)
         CLR   4,5
         BH    @@L111
         LTR   4,4
         BL    @@L110
         LA    3,1(0,0)
         CLR   4,3
         BE    @@L109
         L     2,112(13)
         L     3,4+112(13)
         SRDL  2,32
         DR    2,4
         ST    2,112(13)
         ST    3,4+112(13)
         B     @@L111
@@L109   EQU   *
         L     12,0(,10)
         SLR   3,3
         ST    3,112(13)
         B     @@L111
@@L110   EQU   *
         L     12,0(,10)
         L     2,112(13)
         SR    2,4
         ST    2,112(13)
@@L111   EQU   *
         L     12,0(,10)
         L     9,112(13)
         LR    15,8
         L     2,56(7)
         CLR   2,8
         BNH   @@L124
@@L115   EQU   *
         LR    3,9
         AR    3,15
         LR    4,3
         SRL   4,3
         N     3,=F'7'
         LA    2,1(0,0)
         SLL   2,0(3)
         L     3,108(13)
         IC    3,0(3,4)
         OR    2,3
         L     3,108(13)
         STC   2,0(3,4)
         A     15,=F'1'
         L     2,56(7)
         CLR   2,15
         BH    @@L115
@@L124   EQU   *
         L     12,0(,10)
         MVC   88(4,13),0(11)
         ST    6,92(13)
         L     2,56(7)
         SR    2,8
         ST    2,96(13)
         LA    1,88(,13)
         L     15,=A(@@F8)
         BALR  14,15
         L     2,56(7)
         SR    2,8
         SLL   2,2
         AR    2,6
         A     2,=F'52'
         L     3,0(2)
         A     3,=F'1'
         ST    3,0(2)
         MVC   88(4,13),0(11)
         ST    6,92(13)
         LA    1,88(,13)
         L     15,=V(FFS@CGMO)
         BALR  14,15
         LR    15,5
         B     @@L95
@@L106   EQU   *
         L     12,0(,10)
         MVC   88(4,13),0(11)
         ST    6,92(13)
         ST    9,96(13)
         ST    5,100(13)
         LA    1,88(,13)
         L     15,=A(@@F10)
         BALR  14,15
         LR    9,15
         SLR   15,15
         LTR   9,9
         BL    @@L95
         SLR   15,15
         CLR   15,8
         BNL   @@L126
@@L120   EQU   *
         LR    2,9
         AR    2,15
         LR    4,2
         SRL   4,3
         N     2,=F'7'
         LA    3,1(0,0)
         SLL   3,0(2)
         X     3,=F'-1'
         L     2,108(13)
         IC    2,0(2,4)
         NR    3,2
         L     2,108(13)
         STC   3,0(2,4)
         A     15,=F'1'
         CLR   15,8
         BL    @@L120
@@L126   EQU   *
         L     12,0(,10)
         MVC   88(4,13),0(11)
         ST    6,92(13)
         LCR   2,8
         ST    2,96(13)
         LA    1,88(,13)
         L     15,=A(@@F8)
         BALR  14,15
         LA    4,52(0,0)
         LR    2,5
         SLL   2,2
         AR    2,6
         AR    2,4
         L     3,0(2)
         BCTR  3,0
         ST    3,0(2)
         CLR   8,5
         BE    @@L121
         LR    2,5
         SR    2,8
         SLL   2,2
         AR    2,6
         AR    2,4
         L     3,0(2)
         A     3,=F'1'
         ST    3,0(2)
@@L121   EQU   *
         L     12,0(,10)
         MVI   208(7),1
         MVC   88(4,13),0(11)
         ST    6,92(13)
         LA    1,88(,13)
         L     15,=V(FFS@CGMO)
         BALR  14,15
         L     3,4(11)
         ST    3,124(13)
         L     2,120(13)
         L     3,4+120(13)
         L     7,188(7)
         MR    2,7
         ST    2,120(13)
         ST    3,4+120(13)
         L     15,124(13)
         AR    15,9
@@L95    EQU   *
         L     12,0(,10)
* Function ffs_alloccg epilogue
         PDPEPIL
* Function ffs_alloccg literal pool
         DS    0F
         LTORG
* Function ffs_alloccg page table
         DS    0F
@@PGT11  EQU   *
         DC    A(@@PG11)
         DS    0F
* Function ffs_fragextend,F13 prologue
@@F13    PDPPRLG CINDEX=12,FRAME=120,BASER=12,ENTRY=NO
         B     @@FEN12
         LTORG
@@FEN12  EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG12   EQU   *
         LR    11,1
         L     10,=A(@@PGT12)
* Function ffs_fragextend code
         SLR   6,6
         SLR   7,7
         L     15,4(11)
         L     5,16(11)
         L     8,0(11)
         L     4,1380(8)
         LR    3,15
         SLL   3,4
         LR    2,5
         S     2,12(11)
         L     9,84(8)
         SRL   2,0(9)
         MVC   108(4,13),=F'0'
         C     2,12(3,4)
         BH    @@L127
         LR    9,5
         L     2,84(8)
         SRL   9,0(2)
         L     4,56(8)
         BCTR  4,0
         N     4,8(11)
         L     2,8(11)
         AR    2,9
         BCTR  2,0
         L     3,56(8)
         BCTR  3,0
         NR    2,3
         MVC   108(4,13),=F'0'
         CLR   2,4
         BL    @@L127
         MVC   88(4,13),0(11)
         ST    15,92(13)
         MVC   96(4,13),=F'0'
         LA    2,104(,13)
         ST    2,100(13)
         LA    1,88(,13)
         L     15,=V(FFS@CGGE)
         BALR  14,15
         ST    15,112(13)
         ST    15,108(13)
         LTR   15,15
         BE    @@L127
         B     @@L130
@@L154   EQU   *
         MVC   108(4,13),=F'0'
         B     @@L127
@@L130   EQU   *
         L     12,0(,10)
         L     3,112(13)
         A     3,96(3)
         ST    3,116(13)
         L     6,8(11)
         L     2,188(8)
         CLR   2,6
         BH    @@L133
         LTR   2,2
         BL    @@L132
         LA    15,1(0,0)
         CLR   2,15
         BE    @@L131
         SRDL  6,32
         DR    6,2
         B     @@L133
@@L131   EQU   *
         L     12,0(,10)
         SLR   6,6
         B     @@L133
@@L132   EQU   *
         L     12,0(,10)
         SR    6,2
@@L133   EQU   *
         L     12,0(,10)
         L     5,12(11)
         L     2,84(8)
         SRL   5,0(2)
         CLR   5,9
         BNL   @@L150
@@L138   EQU   *
         LR    2,6
         AR    2,5
         LR    3,2
         SRL   3,3
         L     7,116(13)
         SLR   15,15
         IC    15,0(7,3)
         LR    3,15
         N     2,=F'7'
         SRA   3,0(2)
         X     3,=F'1'
         N     3,=F'1'
         LTR   3,3
         BNE   @@L154
         A     5,=F'1'
         CLR   5,9
         BL    @@L138
@@L150   EQU   *
         L     12,0(,10)
         LR    5,9
         L     2,56(8)
         SR    2,4
         LR    4,2
         CLR   2,9
         BNH   @@L140
@@L143   EQU   *
         LR    2,6
         AR    2,5
         LR    3,2
         SRL   3,3
         L     7,116(13)
         SLR   15,15
         IC    15,0(7,3)
         LR    3,15
         N     2,=F'7'
         SRA   3,0(2)
         X     3,=F'1'
         N     3,=F'1'
         LTR   3,3
         BNE   @@L140
         A     5,=F'1'
         CLR   4,5
         BH    @@L143
@@L140   EQU   *
         L     12,0(,10)
         L     2,12(11)
         L     3,84(8)
         SRL   2,0(3)
         LR    7,5
         SR    7,2
         LR    2,7
         LA    4,52(0,0)
         SLL   2,2
         A     2,112(13)
         AR    2,4
         L     3,0(2)
         BCTR  3,0
         ST    3,0(2)
         CLR   5,9
         BE    @@L144
         LR    2,5
         SR    2,9
         SLL   2,2
         A     2,112(13)
         AR    2,4
         L     3,0(2)
         A     3,=F'1'
         ST    3,0(2)
@@L144   EQU   *
         L     12,0(,10)
         L     5,12(11)
         L     15,84(8)
         SRL   5,0(15)
         CLR   5,9
         BNL   @@L153
@@L148   EQU   *
         LR    2,6
         AR    2,5
         LR    4,2
         SRL   4,3
         N     2,=F'7'
         LA    3,1(0,0)
         SLL   3,0(2)
         X     3,=F'-1'
         L     2,116(13)
         IC    2,0(2,4)
         NR    3,2
         L     7,116(13)
         STC   3,0(7,4)
         MVC   88(4,13),0(11)
         MVC   92(4,13),112(13)
         MVC   96(4,13),=F'-1'
         LA    1,88(,13)
         L     15,=A(@@F8)
         BALR  14,15
         A     5,=F'1'
         CLR   5,9
         BL    @@L148
@@L153   EQU   *
         L     12,0(,10)
         MVI   208(8),1
         MVC   88(4,13),0(11)
         MVC   92(4,13),112(13)
         LA    1,88(,13)
         L     15,=V(FFS@CGMO)
         BALR  14,15
         MVC   108(4,13),8(11)
@@L127   EQU   *
         L     12,0(,10)
         L     15,108(13)
* Function ffs_fragextend epilogue
         PDPEPIL
* Function ffs_fragextend literal pool
         DS    0F
         LTORG
* Function ffs_fragextend page table
         DS    0F
@@PGT12  EQU   *
         DC    A(@@PG12)
         DS    0F
* Function ffs_nodealloccg,F14 prologue
@@F14    PDPPRLG CINDEX=13,FRAME=120,BASER=12,ENTRY=NO
         B     @@FEN13
         LTORG
@@FEN13  EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG13   EQU   *
         LR    11,1
         L     10,=A(@@PGT13)
* Function ffs_nodealloccg code
         SLR   6,6
         SLR   7,7
         ST    6,112(13)
         ST    7,4+112(13)
         L     5,8(11)
         L     8,0(11)
         L     2,1380(8)
         L     3,4(11)
         SLL   3,4
         L     2,8(3,2)
         LR    15,2
         LTR   2,2
         BE    @@L155
         MVC   88(4,13),0(11)
         MVC   92(4,13),4(11)
         MVC   96(4,13),=F'0'
         LA    2,104(,13)
         ST    2,100(13)
         LA    1,88(,13)
         L     15,=V(FFS@CGGE)
         BALR  14,15
         LTR   15,15
         BE    @@L158
         L     2,32(15)
         LTR   2,2
         BNE   @@L157
@@L158   EQU   *
         L     12,0(,10)
         SLR   15,15
         B     @@L155
@@L157   EQU   *
         L     12,0(,10)
         LR    9,15
         A     9,92(15)
         LTR   5,5
         BE    @@L159
         LR    6,5
         L     2,184(8)
         CLR   2,5
         BH    @@L162
         LTR   2,2
         BL    @@L161
         LA    3,1(0,0)
         CLR   2,3
         BE    @@L160
         SRDL  6,32
         DR    6,2
         B     @@L162
@@L160   EQU   *
         L     12,0(,10)
         SLR   6,6
         B     @@L162
@@L161   EQU   *
         L     12,0(,10)
         SR    6,2
@@L162   EQU   *
         L     12,0(,10)
         LR    5,6
         LR    2,6
         SRL   2,3
         SLR   3,3
         IC    3,0(9,2)
         LR    2,3
         LR    3,6
         N     3,=F'7'
         SRA   2,0(3)
         X     2,=F'1'
         N     2,=F'1'
         LTR   2,2
         BNE   @@L164
@@L159   EQU   *
         L     12,0(,10)
         L     5,48(15)
         SLR   4,4
         L     2,184(8)
         LR    3,2
         LTR   2,2
         BNH   @@L173
         LR    6,2
@@L170   EQU   *
         CLR   3,5
         BH    @@L168
         SLR   5,5
@@L168   EQU   *
         L     12,0(,10)
         LR    2,5
         SRL   2,3
         SLR   3,3
         IC    3,0(9,2)
         LR    2,3
         LR    3,5
         N     3,=F'7'
         SRA   2,0(3)
         X     2,=F'1'
         N     2,=F'1'
         LTR   2,2
         BNE   @@L174
         A     4,=F'1'
         A     5,=F'1'
         LR    3,6
         CLR   6,4
         BH    @@L170
@@L173   EQU   *
         L     12,0(,10)
         SLR   15,15
         B     @@L155
@@L174   EQU   *
         L     12,0(,10)
         ST    5,48(15)
@@L164   EQU   *
         L     12,0(,10)
         LR    4,5
         SRL   4,3
         LR    3,5
         N     3,=F'7'
         LA    2,1(0,0)
         SLL   2,0(3)
         IC    3,0(9,4)
         OR    2,3
         STC   2,0(9,4)
         L     2,32(15)
         BCTR  2,0
         ST    2,32(15)
         L     2,200(8)
         BCTR  2,0
         ST    2,200(8)
         L     2,0(11)
         L     3,1380(2)
         L     4,4(11)
         SLL   4,4
         L     2,8(4,3)
         BCTR  2,0
         ST    2,8(4,3)
         L     2,12(11)
         LTR   2,2
         BE    @@L171
         L     2,24(15)
         A     2,=F'1'
         ST    2,24(15)
         L     2,192(8)
         A     2,=F'1'
         ST    2,192(8)
         L     2,0(11)
         L     3,1380(2)
         L     2,0(4,3)
         A     2,=F'1'
         ST    2,0(4,3)
@@L171   EQU   *
         L     12,0(,10)
         MVI   208(8),1
         MVC   88(4,13),0(11)
         ST    15,92(13)
         LA    1,88(,13)
         L     15,=V(FFS@CGMO)
         BALR  14,15
         L     3,4(11)
         ST    3,116(13)
         L     2,112(13)
         L     3,4+112(13)
         L     8,184(8)
         MR    2,8
         ST    2,112(13)
         ST    3,4+112(13)
         L     15,116(13)
         AR    15,5
@@L155   EQU   *
         L     12,0(,10)
* Function ffs_nodealloccg epilogue
         PDPEPIL
* Function ffs_nodealloccg literal pool
         DS    0F
         LTORG
* Function ffs_nodealloccg page table
         DS    0F
@@PGT13  EQU   *
         DC    A(@@PG13)
         DS    0F
* Function ffs_hashalloc,F15 prologue
@@F15    PDPPRLG CINDEX=14,FRAME=112,BASER=12,ENTRY=NO
         B     @@FEN14
         LTORG
@@FEN14  EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG14   EQU   *
         LR    11,1
         L     10,=A(@@PGT14)
* Function ffs_hashalloc code
         SLR   6,6
         SLR   7,7
         L     5,0(11)
         L     9,12(11)
         L     8,16(11)
         L     3,44(5)
         ST    5,88(13)
         MVC   92(4,13),4(11)
         MVC   96(4,13),8(11)
         ST    9,100(13)
         LA    1,88(,13)
         LA    15,0(8)
         BALR  14,15
         LR    2,15
         LTR   15,15
         BNE   @@L175
         B     @@L176
@@L195   EQU   *
         LR    2,15
         B     @@L175
@@L196   EQU   *
         LR    2,15
         B     @@L175
@@L176   EQU   *
         L     12,0(,10)
         L     2,4(11)
         LA    4,1(0,0)
         CLR   4,3
         BNL   @@L192
@@L182   EQU   *
         AR    2,4
         CLR   2,3
         BL    @@L180
         SR    2,3
@@L180   EQU   *
         L     12,0(,10)
         ST    5,88(13)
         ST    2,92(13)
         MVC   96(4,13),=F'0'
         ST    9,100(13)
         LA    1,88(,13)
         LA    15,0(8)
         BALR  14,15
         LTR   15,15
         BNE   @@L195
         AR    4,4
         CLR   4,3
         BL    @@L182
@@L192   EQU   *
         L     12,0(,10)
         L     2,4(11)
         A     2,=F'2'
         LA    4,2(0,0)
         CLR   4,3
         BNL   @@L194
         ST    3,104(13)
@@L190   EQU   *
         LR    6,2
         CLR   3,2
         BH    @@L188
         LTR   3,3
         BL    @@L187
         LA    2,1(0,0)
         CLR   3,2
         BE    @@L186
         SRDL  6,32
         DR    6,3
         B     @@L188
@@L186   EQU   *
         L     12,0(,10)
         SLR   6,6
         B     @@L188
@@L187   EQU   *
         L     12,0(,10)
         S     6,104(13)
@@L188   EQU   *
         L     12,0(,10)
         LR    2,6
         ST    5,88(13)
         ST    6,92(13)
         MVC   96(4,13),=F'0'
         ST    9,100(13)
         LA    1,88(,13)
         LA    15,0(8)
         BALR  14,15
         LTR   15,15
         BNE   @@L196
         A     2,=F'1'
         A     4,=F'1'
         CLR   4,3
         BL    @@L190
@@L194   EQU   *
         L     12,0(,10)
         SLR   2,2
@@L175   EQU   *
         L     12,0(,10)
         LR    15,2
* Function ffs_hashalloc epilogue
         PDPEPIL
* Function ffs_hashalloc literal pool
         DS    0F
         LTORG
* Function ffs_hashalloc page table
         DS    0F
@@PGT14  EQU   *
         DC    A(@@PG14)
         DS    0F
* X-func ffs_alloc prologue
FFS@ALLO PDPPRLG CINDEX=15,FRAME=128,BASER=12,ENTRY=YES
         B     @@FEN15
         LTORG
@@FEN15  EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG15   EQU   *
         LR    11,1
         L     10,=A(@@PGT15)
* Function ffs_alloc code
         SLR   8,8
         SLR   9,9
         LR    4,8
         LR    5,9
         ST    8,120(13)
         ST    9,4+120(13)
         L     3,0(11)
         ST    3,112(13)
         L     2,12(11)
         MVC   0(4,2),=F'0'
         L     2,48(3)
         CL    2,8(11)
         BL    @@L199
         L     2,76(3)
         X     2,=F'-1'
         N     2,8(11)
         LTR   2,2
         BNE   @@L199
         L     15,8(11)
         LTR   15,15
         BNE   @@L198
@@L199   EQU   *
         L     12,0(,10)
         LA    15,22(0,0)
         B     @@L197
@@L198   EQU   *
         L     12,0(,10)
         L     15,112(13)
         L     2,48(15)
         CL    2,8(11)
         BNE   @@L200
         L     2,196(15)
         LA    15,28(0,0)
         LTR   2,2
         BE    @@L197
@@L200   EQU   *
         L     12,0(,10)
         L     2,196(3)
         L     15,96(3)
         SLL   2,0(15)
         A     2,204(3)
         L     9,40(3)
         L     15,112(13)
         L     15,60(15)
         MR    8,15
         LR    4,9
         SRDL  4,32
         LA    8,100(0,0)
         DR    4,8
         SR    2,5
         LA    15,28(0,0)
         BNH   @@L197
         L     15,4(11)
         LTR   15,15
         BE    @@L202
         LR    6,15
         L     4,112(13)
         L     2,188(4)
         SLR   7,7
         CLR   2,15
         BH    @@L206
         LTR   2,2
         BL    @@L205
         LA    5,1(0,0)
         CLR   2,5
         BE    @@L204
         SRDL  6,32
         DR    6,2
         B     @@L206
@@L204   EQU   *
         L     12,0(,10)
         LR    7,15
         B     @@L206
@@L205   EQU   *
         L     12,0(,10)
         LA    7,1(0,0)
@@L206   EQU   *
         L     12,0(,10)
         L     8,112(13)
         CL    7,44(8)
         BNL   @@L202
         L     15,4(11)
         ST    15,120(13)
         L     2,188(8)
         SLR   4,4
         ST    4,124(13)
         CLR   2,15
         BH    @@L209
         LTR   2,2
         BL    @@L208
         LA    8,1(0,0)
         CLR   2,8
         BE    @@L207
         L     4,120(13)
         L     5,4+120(13)
         SRDL  4,32
         DR    4,2
         ST    4,120(13)
         ST    5,4+120(13)
         B     @@L209
@@L207   EQU   *
         L     12,0(,10)
         L     5,120(13)
         ST    5,124(13)
         B     @@L209
@@L208   EQU   *
         L     12,0(,10)
         LA    8,1(0,0)
         ST    8,124(13)
@@L209   EQU   *
         L     12,0(,10)
         L     2,124(13)
         B     @@L203
@@L202   EQU   *
         L     12,0(,10)
         SLR   2,2
@@L203   EQU   *
         L     12,0(,10)
         ST    3,88(13)
         ST    2,92(13)
         MVC   96(4,13),4(11)
         MVC   100(4,13),8(11)
         MVC   104(4,13),=A(@@F12)
         LA    1,88(,13)
         L     15,=A(@@F15)
         BALR  14,15
         LR    2,15
         LA    15,28(0,0)
         LTR   2,2
         BE    @@L197
         L     15,12(11)
         ST    2,0(15)
         SLR   15,15
@@L197   EQU   *
         L     12,0(,10)
* Function ffs_alloc epilogue
         PDPEPIL
* Function ffs_alloc literal pool
         DS    0F
         LTORG
* Function ffs_alloc page table
         DS    0F
@@PGT15  EQU   *
         DC    A(@@PG15)
         DS    0F
* X-func ffs_blkfree prologue
FFS@BLKF PDPPRLG CINDEX=16,FRAME=120,BASER=12,ENTRY=YES
         B     @@FEN16
         LTORG
@@FEN16  EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG16   EQU   *
         LR    11,1
         L     10,=A(@@PGT16)
* Function ffs_blkfree code
         SLR   4,4
         SLR   5,5
         LR    6,4
         LR    7,5
         L     8,0(11)
         L     9,8(11)
         ST    8,104(13)
         L     2,12(11)
         MVC   0(4,2),=F'0'
         L     2,48(8)
         CLR   2,9
         BL    @@L213
         L     2,76(8)
         X     2,=F'-1'
         NR    2,9
         LTR   2,2
         BNE   @@L213
         LTR   9,9
         BE    @@L213
         L     2,56(8)
         BCTR  2,0
         N     2,4(11)
         LR    3,9
         L     15,84(8)
         SRL   3,0(15)
         AR    2,3
         CL    2,56(8)
         BH    @@L213
         L     2,36(8)
         CL    2,4(11)
         BH    @@L212
@@L213   EQU   *
         L     12,0(,10)
         L     2,12(11)
         MVC   0(4,2),=F'22'
         B     @@L211
@@L212   EQU   *
         L     12,0(,10)
         L     4,4(11)
         L     3,104(13)
         L     2,188(3)
         SLR   5,5
         CLR   2,4
         BH    @@L216
         LTR   2,2
         BL    @@L215
         LA    15,1(0,0)
         CLR   2,15
         BE    @@L214
         SRDL  4,32
         DR    4,2
         B     @@L216
@@L214   EQU   *
         L     12,0(,10)
         LR    5,4
         B     @@L216
@@L215   EQU   *
         L     12,0(,10)
         LA    5,1(0,0)
@@L216   EQU   *
         L     12,0(,10)
         ST    8,88(13)
         ST    5,92(13)
         MVC   96(4,13),=F'0'
         MVC   100(4,13),12(11)
         LA    1,88(,13)
         L     15,=V(FFS@CGGE)
         BALR  14,15
         ST    15,108(13)
         LTR   15,15
         BE    @@L211
         A     15,96(15)
         ST    15,112(13)
         L     6,4(11)
         L     3,104(13)
         L     2,188(3)
         CLR   2,6
         BH    @@L220
         LTR   2,2
         BL    @@L219
         LA    4,1(0,0)
         CLR   2,4
         BE    @@L218
         SRDL  6,32
         DR    6,2
         B     @@L220
@@L218   EQU   *
         L     12,0(,10)
         SLR   6,6
         B     @@L220
@@L219   EQU   *
         L     12,0(,10)
         SR    6,2
@@L220   EQU   *
         L     12,0(,10)
         ST    6,4(11)
         L     15,104(13)
         L     2,48(15)
         CLR   2,9
         BNE   @@L221
         LR    2,6
         L     3,96(15)
         SRL   2,0(3)
         ST    15,88(13)
         MVC   92(4,13),112(13)
         ST    2,96(13)
         LA    1,88(,13)
         L     15,=A(@@F4)
         BALR  14,15
         LTR   15,15
         BE    @@L222
         L     4,12(11)
         MVC   0(4,4),=F'117'
         B     @@L211
@@L222   EQU   *
         L     12,0(,10)
         MVC   88(4,13),104(13)
         MVC   92(4,13),112(13)
         ST    2,96(13)
         LA    1,88(,13)
         L     15,=A(@@F5)
         BALR  14,15
         ST    8,88(13)
         MVC   92(4,13),108(13)
         MVC   96(4,13),=F'1'
         LA    1,88(,13)
         L     15,=A(@@F7)
         BALR  14,15
         ST    8,88(13)
         MVC   92(4,13),108(13)
         MVC   96(4,13),4(11)
         MVC   100(4,13),=F'1'
         LA    1,88(,13)
         L     15,=A(@@F9)
         BALR  14,15
         B     @@L223
@@L238   EQU   *
         L     9,12(11)
         MVC   0(4,9),=F'117'
         B     @@L211
@@L221   EQU   *
         L     12,0(,10)
         L     15,104(13)
         L     15,56(15)
         LCR   7,15
         N     7,4(11)
         LR    6,9
         L     2,104(13)
         L     2,84(2)
         SRL   6,0(2)
         SLR   5,5
         CLR   5,6
         BNL   @@L235
@@L228   EQU   *
         L     2,4(11)
         AR    2,5
         LR    3,2
         SRL   3,3
         L     4,112(13)
         SLR   9,9
         IC    9,0(4,3)
         LR    3,9
         N     2,=F'7'
         SRA   3,0(2)
         N     3,=F'1'
         LTR   3,3
         BNE   @@L238
         A     5,=F'1'
         CLR   5,6
         BL    @@L228
@@L235   EQU   *
         L     12,0(,10)
         MVC   88(4,13),104(13)
         MVC   92(4,13),112(13)
         ST    7,96(13)
         LA    1,88(,13)
         L     15,=A(@@F2)
         BALR  14,15
         ST    8,88(13)
         ST    15,92(13)
         L     2,108(13)
         A     2,=F'52'
         ST    2,96(13)
         MVC   100(4,13),=F'-1'
         LA    1,88(,13)
         L     15,=A(FFS@FRAG)
         BALR  14,15
         SLR   5,5
         CLR   5,6
         BNL   @@L237
@@L232   EQU   *
         L     3,4(11)
         AR    3,5
         LR    4,3
         SRL   4,3
         N     3,=F'7'
         LA    2,1(0,0)
         SLL   2,0(3)
         L     15,112(13)
         IC    15,0(15,4)
         OR    2,15
         L     3,112(13)
         STC   2,0(3,4)
         A     5,=F'1'
         CLR   5,6
         BL    @@L232
@@L237   EQU   *
         L     12,0(,10)
         ST    8,88(13)
         MVC   92(4,13),108(13)
         ST    6,96(13)
         LA    1,88(,13)
         L     15,=A(@@F8)
         BALR  14,15
         MVC   88(4,13),104(13)
         MVC   92(4,13),112(13)
         ST    7,96(13)
         LA    1,88(,13)
         L     15,=A(@@F2)
         BALR  14,15
         ST    8,88(13)
         ST    15,92(13)
         L     2,108(13)
         A     2,=F'52'
         ST    2,96(13)
         MVC   100(4,13),=F'1'
         LA    1,88(,13)
         L     15,=A(FFS@FRAG)
         BALR  14,15
         LR    2,7
         L     4,104(13)
         L     4,96(4)
         SRL   2,0(4)
         MVC   88(4,13),104(13)
         MVC   92(4,13),112(13)
         ST    2,96(13)
         LA    1,88(,13)
         L     15,=A(@@F4)
         BALR  14,15
         LTR   15,15
         BE    @@L223
         ST    8,88(13)
         MVC   92(4,13),108(13)
         L     9,104(13)
         L     9,56(9)
         LCR   2,9
         ST    2,96(13)
         LA    1,88(,13)
         L     15,=A(@@F8)
         BALR  14,15
         ST    8,88(13)
         MVC   92(4,13),108(13)
         MVC   96(4,13),=F'1'
         LA    1,88(,13)
         L     15,=A(@@F7)
         BALR  14,15
         ST    8,88(13)
         MVC   92(4,13),108(13)
         ST    7,96(13)
         MVC   100(4,13),=F'1'
         LA    1,88(,13)
         L     15,=A(@@F9)
         BALR  14,15
@@L223   EQU   *
         L     12,0(,10)
         L     15,104(13)
         MVI   208(15),1
         ST    8,88(13)
         MVC   92(4,13),108(13)
         LA    1,88(,13)
         L     15,=V(FFS@CGMO)
         BALR  14,15
@@L211   EQU   *
         L     12,0(,10)
* Function ffs_blkfree epilogue
         PDPEPIL
* Function ffs_blkfree literal pool
         DS    0F
         LTORG
* Function ffs_blkfree page table
         DS    0F
@@PGT16  EQU   *
         DC    A(@@PG16)
         DS    0F
* X-func ffs_realloccg prologue
FFS@REAL PDPPRLG CINDEX=17,FRAME=168,BASER=12,ENTRY=YES
         B     @@FEN17
         LTORG
@@FEN17  EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG17   EQU   *
         LR    11,1
         L     10,=A(@@PGT17)
* Function ffs_realloccg code
         SLR   2,2
         SLR   3,3
         ST    2,120(13)
         ST    3,4+120(13)
         ST    2,160(13)
         ST    3,4+160(13)
         ST    2,128(13)
         ST    3,4+128(13)
         ST    2,136(13)
         ST    3,4+136(13)
         ST    2,144(13)
         ST    3,4+144(13)
         ST    2,152(13)
         ST    3,4+152(13)
         L     9,0(11)
         L     8,12(11)
         LR    3,9
         L     4,20(11)
         MVC   0(4,4),=F'0'
         L     5,24(11)
         MVC   0(4,5),=F'0'
         LTR   8,8
         BE    @@L241
         L     2,48(9)
         CLR   2,8
         BL    @@L241
         CL    2,16(11)
         BL    @@L241
         L     15,16(11)
         CLR   15,8
         BNH   @@L241
         L     15,76(9)
         X     15,=F'-1'
         LR    2,15
         NR    2,8
         LTR   2,2
         BNE   @@L241
         L     2,16(11)
         NR    2,15
         LTR   2,2
         BNE   @@L241
         L     2,4(11)
         LTR   2,2
         BE    @@L241
         L     2,36(9)
         CL    2,4(11)
         BH    @@L240
@@L241   EQU   *
         L     12,0(,10)
         LA    15,22(0,0)
         B     @@L239
@@L240   EQU   *
         L     12,0(,10)
         L     2,196(9)
         L     4,96(9)
         SLL   2,0(4)
         A     2,204(9)
         L     5,40(9)
         ST    5,124(13)
         L     4,120(13)
         L     5,4+120(13)
         L     15,60(9)
         MR    4,15
         ST    4,120(13)
         ST    5,4+120(13)
         ST    5,160(13)
         L     4,160(13)
         L     5,4+160(13)
         SRDL  4,32
         LA    15,100(0,0)
         DR    4,15
         ST    4,160(13)
         ST    5,4+160(13)
         SR    2,5
         LA    15,28(0,0)
         BNH   @@L239
         L     6,4(11)
         L     2,188(9)
         SLR   7,7
         CLR   2,6
         BH    @@L245
         LTR   2,2
         BL    @@L244
         LA    4,1(0,0)
         CLR   2,4
         BE    @@L243
         SRDL  6,32
         DR    6,2
         B     @@L245
@@L243   EQU   *
         L     12,0(,10)
         LR    7,6
         B     @@L245
@@L244   EQU   *
         L     12,0(,10)
         LA    7,1(0,0)
@@L245   EQU   *
         L     12,0(,10)
         ST    7,116(13)
         ST    9,88(13)
         ST    7,92(13)
         MVC   96(4,13),4(11)
         ST    8,100(13)
         MVC   104(4,13),16(11)
         LA    1,88(,13)
         L     15,=A(@@F13)
         BALR  14,15
         LTR   15,15
         BE    @@L246
         L     5,20(11)
         ST    15,0(5)
         SLR   15,15
         B     @@L239
@@L246   EQU   *
         L     12,0(,10)
         L     2,128(3)
         LA    6,1(0,0)
         CR    2,6
         BNE   @@L250
         L     5,16(11)
         L     7,40(3)
         ST    7,132(13)
         L     6,128(13)
         L     7,4+128(13)
         L     15,60(3)
         MR    6,15
         ST    6,128(13)
         ST    7,4+128(13)
         ST    7,136(13)
         L     6,136(13)
         L     7,4+136(13)
         SRDL  6,32
         LA    15,200(0,0)
         DR    6,15
         ST    6,136(13)
         ST    7,4+136(13)
         L     2,204(3)
         CR    2,7
         BNL   @@L247
         MVC   128(4,3),=F'0'
         B     @@L247
@@L250   EQU   *
         L     12,0(,10)
         L     5,48(3)
         L     2,60(3)
         LA    4,4(0,0)
         CR    2,4
         BNH   @@L247
         L     6,40(3)
         ST    6,148(13)
         L     6,144(13)
         L     7,4+144(13)
         L     15,60(3)
         MR    6,15
         ST    6,144(13)
         ST    7,4+144(13)
         ST    7,152(13)
         L     6,152(13)
         L     7,4+152(13)
         SRDL  6,32
         LA    15,200(0,0)
         DR    6,15
         ST    6,152(13)
         ST    7,4+152(13)
         L     2,204(3)
         CR    2,7
         BNH   @@L247
         MVC   128(4,3),=F'1'
         L     5,16(11)
@@L247   EQU   *
         L     12,0(,10)
         ST    9,88(13)
         MVC   92(4,13),116(13)
         MVC   96(4,13),8(11)
         ST    5,100(13)
         MVC   104(4,13),=A(@@F12)
         LA    1,88(,13)
         L     15,=A(@@F15)
         BALR  14,15
         LR    4,15
         LA    15,28(0,0)
         LTR   4,4
         BE    @@L239
         CL    5,16(11)
         BNH   @@L253
         ST    9,88(13)
         L     2,16(11)
         L     3,84(3)
         SRL   2,0(3)
         AR    2,4
         ST    2,92(13)
         LR    2,5
         S     2,16(11)
         ST    2,96(13)
         LA    2,112(,13)
         ST    2,100(13)
         LA    1,88(,13)
         L     15,=A(FFS@BLKF)
         BALR  14,15
         L     2,112(13)
         LR    15,2
         LTR   2,2
         BNE   @@L239
@@L253   EQU   *
         L     12,0(,10)
         L     2,20(11)
         ST    4,0(2)
         L     3,24(11)
         MVC   0(4,3),=F'1'
         SLR   15,15
@@L239   EQU   *
         L     12,0(,10)
* Function ffs_realloccg epilogue
         PDPEPIL
* Function ffs_realloccg literal pool
         DS    0F
         LTORG
* Function ffs_realloccg page table
         DS    0F
@@PGT17  EQU   *
         DC    A(@@PG17)
         DS    0F
* X-func ffs_blkpref prologue
FFS@BLKP PDPPRLG CINDEX=18,FRAME=136,BASER=12,ENTRY=YES
         B     @@FEN18
         LTORG
@@FEN18  EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG18   EQU   *
         LR    11,1
         L     10,=A(@@PGT18)
* Function ffs_blkpref code
         SLR   4,4
         SLR   5,5
         ST    4,88(13)
         ST    5,4+88(13)
         ST    4,96(13)
         ST    5,4+96(13)
         ST    4,104(13)
         ST    5,4+104(13)
         ST    4,112(13)
         ST    5,4+112(13)
         ST    4,120(13)
         ST    5,4+120(13)
         ST    4,128(13)
         ST    5,4+128(13)
         L     15,0(11)
         L     4,12(11)
         L     2,92(15)
         CLR   2,4
         BH    @@L260
         LTR   2,2
         BL    @@L259
         LA    3,1(0,0)
         CLR   2,3
         BE    @@L258
         SRDL  4,32
         DR    4,2
         B     @@L260
@@L258   EQU   *
         L     12,0(,10)
         SLR   4,4
         B     @@L260
@@L259   EQU   *
         L     12,0(,10)
         SR    4,2
@@L260   EQU   *
         L     12,0(,10)
         LTR   4,4
         BE    @@L257
         L     2,12(11)
         SLL   2,2
         A     2,16(11)
         A     2,=F'-4'
         L     2,0(2)
         LTR   2,2
         BNE   @@L256
@@L257   EQU   *
         L     12,0(,10)
         L     2,116(15)
         A     2,=F'12'
         CL    2,8(11)
         BNH   @@L261
         L     8,4(11)
         L     2,184(15)
         SLR   9,9
         CLR   2,8
         BH    @@L264
         LTR   2,2
         BL    @@L263
         LA    4,1(0,0)
         CLR   2,4
         BE    @@L262
         SRDL  8,32
         DR    8,2
         B     @@L264
@@L262   EQU   *
         L     12,0(,10)
         LR    9,8
         B     @@L264
@@L263   EQU   *
         L     12,0(,10)
         LA    9,1(0,0)
@@L264   EQU   *
         L     12,0(,10)
         ST    9,92(13)
         L     2,88(13)
         L     3,4+88(13)
         L     4,188(15)
         MR    2,4
         ST    2,88(13)
         ST    3,4+88(13)
         A     3,56(15)
         LR    15,3
         B     @@L255
@@L261   EQU   *
         L     12,0(,10)
         L     6,4(11)
         L     2,184(15)
         SLR   7,7
         CLR   2,6
         BH    @@L267
         LTR   2,2
         BL    @@L266
         LA    5,1(0,0)
         CLR   2,5
         BE    @@L265
         SRDL  6,32
         DR    6,2
         B     @@L267
@@L265   EQU   *
         L     12,0(,10)
         LR    7,6
         B     @@L267
@@L266   EQU   *
         L     12,0(,10)
         LA    7,1(0,0)
@@L267   EQU   *
         L     12,0(,10)
         L     2,8(11)
         ST    2,96(13)
         L     2,92(15)
         SLR   3,3
         ST    3,100(13)
         L     4,96(13)
         CLR   2,4
         BH    @@L270
         LTR   2,2
         BL    @@L269
         LA    5,1(0,0)
         CLR   2,5
         BE    @@L268
         L     4,96(13)
         L     5,4+96(13)
         SRDL  4,32
         DR    4,2
         ST    4,96(13)
         ST    5,4+96(13)
         B     @@L270
@@L268   EQU   *
         L     12,0(,10)
         L     5,96(13)
         ST    5,100(13)
         B     @@L270
@@L269   EQU   *
         L     12,0(,10)
         LA    2,1(0,0)
         ST    2,100(13)
@@L270   EQU   *
         L     12,0(,10)
         L     3,100(13)
         AR    3,7
         ST    3,104(13)
         L     2,44(15)
         CLR   2,3
         BH    @@L273
         LTR   2,2
         BL    @@L272
         LA    5,1(0,0)
         CLR   2,5
         BE    @@L271
         L     4,104(13)
         L     5,4+104(13)
         SRDL  4,32
         DR    4,2
         ST    4,104(13)
         ST    5,4+104(13)
         B     @@L273
@@L271   EQU   *
         L     12,0(,10)
         SLR   5,5
         ST    5,104(13)
         B     @@L273
@@L272   EQU   *
         L     12,0(,10)
         L     3,104(13)
         SR    3,2
         ST    3,104(13)
@@L273   EQU   *
         L     12,0(,10)
         L     7,104(13)
         L     4,196(15)
         ST    4,112(13)
         L     2,44(15)
         SLR   5,5
         ST    5,116(13)
         CLR   2,4
         BH    @@L276
         LTR   2,2
         BL    @@L275
         LA    4,1(0,0)
         CLR   2,4
         BE    @@L274
         L     4,112(13)
         L     5,4+112(13)
         SRDL  4,32
         DR    4,2
         ST    4,112(13)
         ST    5,4+112(13)
         B     @@L276
@@L274   EQU   *
         L     12,0(,10)
         L     5,112(13)
         ST    5,116(13)
         B     @@L276
@@L275   EQU   *
         L     12,0(,10)
         LA    2,1(0,0)
         ST    2,116(13)
@@L276   EQU   *
         L     12,0(,10)
         L     6,116(13)
         LR    3,7
         L     2,44(15)
         CLR   2,7
         BNH   @@L288
         L     4,0(11)
         L     5,1380(4)
         LR    4,2
@@L281   EQU   *
         LR    2,3
         SLL   2,4
         L     2,4(2,5)
         CLR   2,6
         BNL   @@L291
         A     3,=F'1'
         CLR   4,3
         BH    @@L281
@@L288   EQU   *
         L     12,0(,10)
         SLR   3,3
         L     5,0(11)
         L     4,1380(5)
@@L286   EQU   *
         LR    2,3
         SLL   2,4
         L     2,4(2,4)
         CLR   2,6
         BNL   @@L292
         A     3,=F'1'
         CLR   3,7
         BNH   @@L286
         SLR   15,15
         B     @@L255
@@L291   EQU   *
         L     12,0(,10)
         ST    3,724(15)
         ST    3,124(13)
         L     2,120(13)
         L     3,4+120(13)
         L     4,188(15)
         MR    2,4
         ST    2,120(13)
         ST    3,4+120(13)
         A     3,56(15)
         LR    15,3
         B     @@L255
@@L292   EQU   *
         L     12,0(,10)
         ST    3,724(15)
         ST    3,132(13)
         L     2,128(13)
         L     3,4+128(13)
         L     4,188(15)
         MR    2,4
         ST    2,128(13)
         ST    3,4+128(13)
         A     3,56(15)
         LR    15,3
         B     @@L255
@@L256   EQU   *
         L     12,0(,10)
         L     2,12(11)
         SLL   2,2
         A     2,16(11)
         A     2,=F'-4'
         L     15,56(15)
         A     15,0(2)
@@L255   EQU   *
         L     12,0(,10)
* Function ffs_blkpref epilogue
         PDPEPIL
* Function ffs_blkpref literal pool
         DS    0F
         LTORG
* Function ffs_blkpref page table
         DS    0F
@@PGT18  EQU   *
         DC    A(@@PG18)
         DS    0F
* X-func ffs_dirpref prologue
FFS@DIRP PDPPRLG CINDEX=19,FRAME=104,BASER=12,ENTRY=YES
         B     @@FEN19
         LTORG
@@FEN19  EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG19   EQU   *
         LR    11,1
         L     10,=A(@@PGT19)
* Function ffs_dirpref code
         SLR   2,2
         SLR   3,3
         LR    4,2
         LR    5,3
         ST    2,96(13)
         ST    3,4+96(13)
         L     6,0(11)
         LR    7,6
         L     2,200(6)
         SRDA  2,32
         D     2,44(6)
         ST    3,88(13)
         L     4,196(6)
         SRDA  4,32
         D     4,44(6)
         ST    5,92(13)
         L     9,184(6)
         SLR   15,15
         LR    5,15
         L     2,44(6)
         LTR   2,2
         BNH   @@L300
         L     4,1380(6)
         LR    8,2
@@L298   EQU   *
         LR    3,5
         SLL   3,4
         L     6,0(3,4)
         CR    6,9
         BNL   @@L296
         L     2,8(3,4)
         C     2,88(13)
         BL    @@L296
         L     2,4(3,4)
         C     2,92(13)
         BL    @@L296
         LR    15,5
         LR    9,6
@@L296   EQU   *
         L     12,0(,10)
         A     5,=F'1'
         CLR   8,5
         BH    @@L298
@@L300   EQU   *
         L     12,0(,10)
         ST    15,100(13)
         L     2,96(13)
         L     3,4+96(13)
         L     7,184(7)
         MR    2,7
         LR    15,3
* Function ffs_dirpref epilogue
         PDPEPIL
* Function ffs_dirpref literal pool
         DS    0F
         LTORG
* Function ffs_dirpref page table
         DS    0F
@@PGT19  EQU   *
         DC    A(@@PG19)
         DS    0F
* X-func ffs_valloc prologue
FFS@VALL PDPPRLG CINDEX=20,FRAME=112,BASER=12,ENTRY=YES
         B     @@FEN20
         LTORG
@@FEN20  EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG20   EQU   *
         LR    11,1
         L     10,=A(@@PGT20)
* Function ffs_valloc code
         L     7,0(11)
         L     8,8(11)
         L     9,12(11)
         LR    6,7
         MVC   0(4,9),=F'0'
         L     2,200(7)
         LA    3,28(0,0)
         LTR   2,2
         BE    @@L301
         L     15,4(11)
         LTR   8,8
         BE    @@L304
         ST    7,88(13)
         LA    1,88(,13)
         L     15,=A(FFS@DIRP)
         BALR  14,15
@@L304   EQU   *
         L     12,0(,10)
         ST    7,88(13)
         LR    4,15
         L     2,184(6)
         SLR   5,5
         CLR   2,15
         BH    @@L307
         LTR   2,2
         BL    @@L306
         LA    3,1(0,0)
         CLR   2,3
         BE    @@L305
         SRDL  4,32
         DR    4,2
         B     @@L307
@@L305   EQU   *
         L     12,0(,10)
         LR    5,15
         B     @@L307
@@L306   EQU   *
         L     12,0(,10)
         LA    5,1(0,0)
@@L307   EQU   *
         L     12,0(,10)
         ST    5,92(13)
         ST    15,96(13)
         ST    8,100(13)
         MVC   104(4,13),=A(@@F14)
         LA    1,88(,13)
         L     15,=A(@@F15)
         BALR  14,15
         LA    3,28(0,0)
         LTR   15,15
         BE    @@L301
         ST    15,0(9)
         SLR   3,3
@@L301   EQU   *
         L     12,0(,10)
         LR    15,3
* Function ffs_valloc epilogue
         PDPEPIL
* Function ffs_valloc literal pool
         DS    0F
         LTORG
* Function ffs_valloc page table
         DS    0F
@@PGT20  EQU   *
         DC    A(@@PG20)
         DS    0F
* X-func ffs_vfree prologue
FFS@VFRE PDPPRLG CINDEX=21,FRAME=120,BASER=12,ENTRY=YES
         B     @@FEN21
         LTORG
@@FEN21  EQU   *
         DROP  12
         BALR  12,0
         USING *,12
@@PG21   EQU   *
         LR    11,1
         L     10,=A(@@PGT21)
* Function ffs_vfree code
         SLR   2,2
         SLR   3,3
         LR    6,2
         LR    7,3
         LR    8,2
         LR    9,3
         L     5,4(11)
         MVC   108(4,13),0(11)
         LR    2,5
         L     15,0(11)
         L     4,184(15)
         SLR   3,3
         CLR   4,5
         BH    @@L312
         LTR   4,4
         BL    @@L311
         LA    15,1(0,0)
         CLR   4,15
         BE    @@L310
         SRDL  2,32
         DR    2,4
         B     @@L312
@@L310   EQU   *
         L     12,0(,10)
         LR    3,5
         B     @@L312
@@L311   EQU   *
         L     12,0(,10)
         LA    3,1(0,0)
@@L312   EQU   *
         L     12,0(,10)
         ST    3,112(13)
         L     2,108(13)
         L     7,184(2)
         L     3,44(2)
         MR    6,3
         LA    3,22(0,0)
         CLR   5,7
         BNL   @@L309
         MVC   88(4,13),0(11)
         MVC   92(4,13),112(13)
         MVC   96(4,13),=F'0'
         LA    2,104(,13)
         ST    2,100(13)
         LA    1,88(,13)
         L     15,=V(FFS@CGGE)
         BALR  14,15
         LTR   15,15
         BNE   @@L314
         L     3,104(13)
         B     @@L309
@@L314   EQU   *
         L     12,0(,10)
         LR    6,15
         A     6,92(15)
         LR    8,5
         L     3,108(13)
         L     2,184(3)
         CLR   2,5
         BH    @@L317
         LTR   2,2
         BL    @@L316
         LA    3,1(0,0)
         CLR   2,3
         BE    @@L315
         SRDL  8,32
         DR    8,2
         B     @@L317
@@L315   EQU   *
         L     12,0(,10)
         SLR   8,8
         B     @@L317
@@L316   EQU   *
         L     12,0(,10)
         SR    8,2
@@L317   EQU   *
         L     12,0(,10)
         LR    2,8
         SRL   2,3
         SLR   3,3
         IC    3,0(6,2)
         LR    2,3
         LR    3,8
         N     3,=F'7'
         SRA   2,0(3)
         X     2,=F'1'
         N     2,=F'1'
         LA    3,117(0,0)
         LTR   2,2
         BNE   @@L309
         LR    4,8
         SRL   4,3
         LR    3,8
         N     3,=F'7'
         LA    2,1(0,0)
         SLL   2,0(3)
         X     2,=F'-1'
         IC    3,0(6,4)
         NR    2,3
         STC   2,0(6,4)
         C     8,48(15)
         BNL   @@L319
         ST    8,48(15)
@@L319   EQU   *
         L     12,0(,10)
         L     2,32(15)
         A     2,=F'1'
         ST    2,32(15)
         L     3,108(13)
         L     2,200(3)
         A     2,=F'1'
         ST    2,200(3)
         L     2,0(11)
         L     3,1380(2)
         L     4,112(13)
         SLL   4,4
         L     2,8(4,3)
         A     2,=F'1'
         ST    2,8(4,3)
         L     2,8(11)
         LTR   2,2
         BE    @@L320
         L     2,24(15)
         BCTR  2,0
         ST    2,24(15)
         L     3,108(13)
         L     2,192(3)
         BCTR  2,0
         ST    2,192(3)
         L     2,0(11)
         L     3,1380(2)
         L     2,0(4,3)
         BCTR  2,0
         ST    2,0(4,3)
@@L320   EQU   *
         L     12,0(,10)
         L     3,108(13)
         MVI   208(3),1
         MVC   88(4,13),0(11)
         ST    15,92(13)
         LA    1,88(,13)
         L     15,=V(FFS@CGMO)
         BALR  14,15
         SLR   3,3
@@L309   EQU   *
         L     12,0(,10)
         LR    15,3
* Function ffs_vfree epilogue
         PDPEPIL
* Function ffs_vfree literal pool
         DS    0F
         LTORG
* Function ffs_vfree page table
         DS    0F
@@PGT21  EQU   *
         DC    A(@@PG21)
         END
