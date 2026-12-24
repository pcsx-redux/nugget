# The drive without a disc

Every command of the drive, sent to an SCPH-1000, an SCPH-1001 (lid open, stat 10h), and an SCPH-5501 (lid closed, nothing in the drive, stat 00h). The three agree.

| Commands | Answer |
|---|---|
| GetStat 01h, Setmode 0Eh, Getparam 0Fh, Test 19h (sub 20h), Reset 1Ch | the usual INT3 |
| Init 0Ah, ReadTOC 1Eh | INT3(stat), and INT2(stat) within a millisecond; the motor stays off |
| GetID 1Ah, lid closed | INT3(00h), then INT5(08h,40h, 00h,00h, 00h,00h,00h,00h) |
| GetID 1Ah, lid open | INT5(11h,80h) |
| all others: Setloc, Play, Forward, Backward, ReadN, MotorOn, Stop, Pause, Mute, Demute, Setfilter, GetlocL, GetlocP, SetSession, GetTN, GetTD, SeekL, SeekP, ReadS, GetQ | INT5(stat+01h,80h) |

A wrong number of parameters (error 20h) and an unknown opcode (40h) are noticed first. The values are not looked at: Setloc 00:60:00, GetTD 1Ah and SetSession 0, which get error 10h with a disc in the drive, get 80h here.

With the lid closed the drive looks for a disc after power-on or a Reset, for more than 3 seconds. Setloc and Play get INT3 then, and an invalid Setloc error 10h. The test waits before it starts.
