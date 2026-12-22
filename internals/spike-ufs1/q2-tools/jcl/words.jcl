//UFS1WRD  JOB (ACCT),'UFS1 WORDS',CLASS=A,MSGCLASS=H,MSGLEVEL=(1,1)
//*
//* Spike ufsd#209 q2, question (d): the same image with the value 37 planted in
//* bytes 120-123 of every inode (scripts/spare-words.py) is read from MVS; the
//* inode dump shows where the words are, and the file still reads.
//*
//READ     EXEC PGM=UFS1RD,REGION=2048K
//STEPLIB  DD  DISP=SHR,DSN=UFS1RD.DEV.LINKLIB
//SYSPRINT DD  SYSOUT=*
//SYSTERM  DD  SYSOUT=*
//SYSUDUMP DD  SYSOUT=*
//IMAGE    DD  DISP=SHR,DSN=IBMUSER.UFS1.MODREV
//SYSIN    DD  *
INO 2
INO 4
SUM /dir1/big.bin
PATTERN /dir1/big.bin 13 5 253
/*
//
