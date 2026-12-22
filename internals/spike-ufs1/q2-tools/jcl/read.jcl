//UFS1RD   JOB (ACCT),'UFS1 READ',CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)
//*
//* Spike ufsd#209 q2: read a big-endian UFS1 image that was loaded unchanged
//* into a BDAM data set (RECFM=U, BLKSIZE=4096).  Read-only.
//*
//READ     EXEC PGM=UFS1RD,REGION=2048K
//STEPLIB  DD  DISP=SHR,DSN=UFS1RD.DEV.LINKLIB
//SYSPRINT DD  SYSOUT=*
//SYSTERM  DD  SYSOUT=*
//SYSUDUMP DD  SYSOUT=*
//IMAGE    DD  DISP=SHR,DSN=IBMUSER.UFS1.IMAGE
//SYSIN    DD  *
IMGSUM 512
RAW 0
RAW 2
SB
INO 2
LS /
LS /dir1
CAT /hello.txt
CAT /dir1/note.txt
SUM /hello.txt
SUM /dir1/note.txt
SUM /dir1/pattern.bin
PATTERN /dir1/pattern.bin 7 3 251
SUM /dir1/big.bin
PATTERN /dir1/big.bin 13 5 253
SUM /nothere
/*
//
