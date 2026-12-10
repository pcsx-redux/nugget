/*

MIT License

Copyright (c) 2026 PCSX-Redux authors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

*/

# isqrt: floor(sqrt(a0)).

# For n < 256, it goes to a byte table.
# In other cases, n is normalized by an even shift 2k. For values above >= 2^30,
# no shift is needed. Otherwise, the GTE leading-zero counter gives it. Then, one table
# word per 2^23 of the normalized value m (a<<12 | b) gives a linear estimate E = w + d*b
# as a 16.16 fixed point of sqrt(m). After that, E >> (16+k) is the answer unless the
# fraction is within the estimate's error window (3*b) of an integer. Only then is it
# fixed with one single square, minimizing the number of multiplications.

# Layout: 256-byte sqrt table, the code, then the word table at isqrt_base + 512. The code is
# padded to 512 bytes so the word table starts precisely at isqrt_base + 512, and the code is
# currently slightly less than 256 bytes, at 59 instructions, for a budget of 64. This gives
# us 384 entries in the word table.

    .set noreorder
    .section .text.isqrt, "ax", @progbits
    .balign 16
.Lisqrt_base:
    .byte 0, 1, 1, 1, 2, 2, 2, 2, 2, 3, 3, 3, 3, 3, 3, 3
    .byte 4, 4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5, 5, 5, 5
    .byte 5, 5, 5, 5, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6
    .byte 6, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7
    .byte 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8
    .byte 8, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9
    .byte 9, 9, 9, 9, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10
    .byte 10, 10, 10, 10, 10, 10, 10, 10, 10, 11, 11, 11, 11, 11, 11, 11
    .byte 11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11
    .byte 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12, 12
    .byte 12, 12, 12, 12, 12, 12, 12, 12, 12, 13, 13, 13, 13, 13, 13, 13
    .byte 13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 13
    .byte 13, 13, 13, 13, 14, 14, 14, 14, 14, 14, 14, 14, 14, 14, 14, 14
    .byte 14, 14, 14, 14, 14, 14, 14, 14, 14, 14, 14, 14, 14, 14, 14, 14
    .byte 14, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15
    .byte 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15
    .global isqrt
    .type isqrt, @function
isqrt:
    lui   $t1, %hi(.Lisqrt_base)
    srl   $t3, $a0, 30
    bnez  $t3, .Lbigger_than_2_30
    mtc2  $a0, $30
    sltiu $t4, $a0, 256
    bnez  $t4, .Lless_than_256
    mfc2  $t2, $31
    nop
    andi  $t3, $t2, 0x3e
    sllv  $t4, $a0, $t3
    srl   $t5, $t4, 21
    andi  $t5, 0x7fc
    addu  $t5, $t1
    lw    $t6, %lo(.Lisqrt_base)($t5)
    srl   $t7, $t4, 12
    andi  $t7, 0x7ff
    srl   $t2, $t2, 1
    addiu $t3, $t2, 16
    negu  $t4, $t3
    andi  $t8, $t6, 0xfff
    mult  $t7, $t8
    sll   $t9, $t8, 1
    addu  $t9, $t8
    sllv  $t9, $t9, $t4
    mflo  $t5
    addu  $t6, $t5
    sllv  $t7, $t6, $t4
    sltu  $t7, $t9
    bnez  $t7, .Lneed_one_more_square
    srlv  $v0, $t6, $t3
    jr    $ra
    nop
.Lbigger_than_2_30:
    srl   $t5, $a0, 21
    andi  $t5, 0x7fc
    addu  $t5, $t1
    lw    $t6, %lo(.Lisqrt_base)($t5)
    srl   $t7, $a0, 12
    andi  $t7, 0x7ff
    andi  $t8, $t6, 0xfff
    mult  $t7, $t8
    sll   $t9, $t8, 1
    addu  $t9, $t8
    mflo  $t5
    addu  $t6, $t5
    andi  $t4, $t6, 0xffff
    sltu  $t4, $t9
    bnez  $t4, .Lneed_one_more_square
    srl   $v0, $t6, 16
    jr    $ra
    nop
.Lneed_one_more_square:
    mult  $v0, $v0
    mflo  $t9
    sltu  $t9, $a0, $t9
    jr    $ra
    subu  $v0, $t9
.Lless_than_256:
    addu  $t4, $a0, $t1
    lbu   $v0, %lo(.Lisqrt_base)($t4)
    jr    $ra
    nop
.Lisqrt_end:
    .space 512 - (.Lisqrt_end - .Lisqrt_base)
# isqrt_tab:
    .word 0x80001ff9
    .word 0x807fdfe9
    .word 0x80ff1fda
    .word 0x817defc9
    .word 0x81fc2fbb
    .word 0x8279ffab
    .word 0x82f75f9b
    .word 0x83742f8e
    .word 0x83f09f7f
    .word 0x846c8f71
    .word 0x84e80f62
    .word 0x85631f54
    .word 0x85ddbf45
    .word 0x8657ef37
    .word 0x86d19f2b
    .word 0x874aef1e
    .word 0x87c3cf10
    .word 0x883c4f02
    .word 0x88b45ef5
    .word 0x892bfee9
    .word 0x89a33edb
    .word 0x8a1a0ed0
    .word 0x8a908ec1
    .word 0x8b068eb6
    .word 0x8b7c3ea8
    .word 0x8bf17e9d
    .word 0x8c665e91
    .word 0x8cdade85
    .word 0x8d4efe7a
    .word 0x8dc2ce6c
    .word 0x8e362e61
    .word 0x8ea92e56
    .word 0x8f1bde4a
    .word 0x8f8e2e3e
    .word 0x90001e34
    .word 0x9071be28
    .word 0x90e2fe1d
    .word 0x9153de13
    .word 0x91c46e09
    .word 0x9234adfd
    .word 0x92a48df3
    .word 0x93141de9
    .word 0x93835ddd
    .word 0x93f24dd2
    .word 0x9460ddc8
    .word 0x94cf1dbe
    .word 0x953d0db5
    .word 0x95aaadab
    .word 0x9617fda1
    .word 0x9684fd97
    .word 0x96f1ad8e
    .word 0x975e1d82
    .word 0x97ca2d79
    .word 0x9835fd6f
    .word 0x98a17d66
    .word 0x990cad5c
    .word 0x99778d54
    .word 0x99e22d4b
    .word 0x9a4c7d42
    .word 0x9ab68d38
    .word 0x9b204d30
    .word 0x9b89cd26
    .word 0x9bf2fd1d
    .word 0x9c5bed14
    .word 0x9cc48d0c
    .word 0x9d2ced04
    .word 0x9d950cfa
    .word 0x9dfcdcf3
    .word 0x9e646ceb
    .word 0x9ecbbce2
    .word 0x9f32ccd9
    .word 0x9f998cd2
    .word 0xa0001cc9
    .word 0xa0665cc1
    .word 0xa0cc6cb8
    .word 0xa1322cb0
    .word 0xa197aca9
    .word 0xa1fceca2
    .word 0xa261fc98
    .word 0xa2c6bc91
    .word 0xa32b4c89
    .word 0xa38f8c82
    .word 0xa3f39c7a
    .word 0xa4576c73
    .word 0xa4bafc6c
    .word 0xa51e5c63
    .word 0xa5816c5e
    .word 0xa5e45c54
    .word 0xa646fc4d
    .word 0xa6a96c46
    .word 0xa70b9c3f
    .word 0xa76d8c39
    .word 0xa7cf4c31
    .word 0xa830dc29
    .word 0xa8921c24
    .word 0xa8f33c1b
    .word 0xa9541c14
    .word 0xa9b4bc0e
    .word 0xaa152c08
    .word 0xaa756c00
    .word 0xaad56bf9
    .word 0xab353bf2
    .word 0xab94cbed
    .word 0xabf42be7
    .word 0xac535be0
    .word 0xacb25bd8
    .word 0xad111bd2
    .word 0xad6fabcc
    .word 0xadce0bc5
    .word 0xae2c3bbf
    .word 0xae8a2bb9
    .word 0xaee7ebb4
    .word 0xaf458bac
    .word 0xafa2eba5
    .word 0xb0001b9f
    .word 0xb05d1b99
    .word 0xb0b9eb93
    .word 0xb1167b8f
    .word 0xb172eb88
    .word 0xb1cf2b82
    .word 0xb22b3b7b
    .word 0xb2871b75
    .word 0xb2e2bb71
    .word 0xb33e3b6c
    .word 0xb3999b64
    .word 0xb3f4bb5e
    .word 0xb44fab59
    .word 0xb4aa6b54
    .word 0xb5050b4e
    .word 0xb55f7b47
    .word 0xb5b9bb42
    .word 0xb613cb3c
    .word 0xb66dab38
    .word 0xb6c76b31
    .word 0xb720fb2c
    .word 0xb77a5b26
    .word 0xb7d38b21
    .word 0xb82c9b1c
    .word 0xb8857b16
    .word 0xb8de2b12
    .word 0xb936bb0c
    .word 0xb98f1b07
    .word 0xb9e74b02
    .word 0xba3f5afd
    .word 0xba973af8
    .word 0xbaeefaf2
    .word 0xbb468aed
    .word 0xbb9deae9
    .word 0xbbf52ae4
    .word 0xbc4c4ade
    .word 0xbca33ad8
    .word 0xbcf9fad4
    .word 0xbd509acf
    .word 0xbda71aca
    .word 0xbdfd6ac5
    .word 0xbe538ac1
    .word 0xbea98abc
    .word 0xbeff6ab7
    .word 0xbf551ab3
    .word 0xbfaaaaae
    .word 0xc0000aaa
    .word 0xc0555aa3
    .word 0xc0aa7a9e
    .word 0xc0ff6a9b
    .word 0xc1543a96
    .word 0xc1a8ea91
    .word 0xc1fd6a8e
    .word 0xc251da87
    .word 0xc2a60a85
    .word 0xc2fa2a7f
    .word 0xc34e1a7c
    .word 0xc3a1fa75
    .word 0xc3f59a73
    .word 0xc4492a6d
    .word 0xc49c9a68
    .word 0xc4efda64
    .word 0xc542fa5f
    .word 0xc595fa5b
    .word 0xc5e8ca58
    .word 0xc63b8a52
    .word 0xc68e1a4f
    .word 0xc6e08a4b
    .word 0xc732da47
    .word 0xc7850a42
    .word 0xc7d71a3d
    .word 0xc8290a39
    .word 0xc87aca36
    .word 0xc8cc7a31
    .word 0xc91dfa2e
    .word 0xc96f6a28
    .word 0xc9c0aa25
    .word 0xca11ca22
    .word 0xca62da1c
    .word 0xcab3ba19
    .word 0xcb047a15
    .word 0xcb551a12
    .word 0xcba5aa0c
    .word 0xcbf60a09
    .word 0xcc464a05
    .word 0xcc967a00
    .word 0xcce679fd
    .word 0xcd3659fa
    .word 0xcd8629f5
    .word 0xcdd5c9f2
    .word 0xce2559ed
    .word 0xce74c9e9
    .word 0xcec409e7
    .word 0xcf1339e3
    .word 0xcf6249df
    .word 0xcfb139dc
    .word 0xd00009d8
    .word 0xd04ec9d3
    .word 0xd09d59d1
    .word 0xd0ebd9cc
    .word 0xd13a39c8
    .word 0xd18879c5
    .word 0xd1d699c1
    .word 0xd224a9bd
    .word 0xd27289ba
    .word 0xd2c059b6
    .word 0xd30e09b2
    .word 0xd35b99af
    .word 0xd3a909ac
    .word 0xd3f669a8
    .word 0xd443a9a4
    .word 0xd490c9a1
    .word 0xd4ddc99e
    .word 0xd52ab99a
    .word 0xd5778996
    .word 0xd5c43993
    .word 0xd610d98f
    .word 0xd65d498d
    .word 0xd6a9a98a
    .word 0xd6f5f985
    .word 0xd7421983
    .word 0xd78e297f
    .word 0xd7da197c
    .word 0xd825f979
    .word 0xd871b975
    .word 0xd8bd5973
    .word 0xd908e96f
    .word 0xd954596b
    .word 0xd99fb967
    .word 0xd9eae965
    .word 0xda360962
    .word 0xda81195e
    .word 0xdacc095a
    .word 0xdb16d958
    .word 0xdb619954
    .word 0xdbac3951
    .word 0xdbf6c94d
    .word 0xdc41394a
    .word 0xdc8b8948
    .word 0xdcd5c944
    .word 0xdd1fe942
    .word 0xdd69f93e
    .word 0xddb3e93b
    .word 0xddfdc938
    .word 0xde478935
    .word 0xde912933
    .word 0xdedab930
    .word 0xdf24392c
    .word 0xdf6d9929
    .word 0xdfb6e926
    .word 0xe0000924
    .word 0xe0492920
    .word 0xe092291e
    .word 0xe0db191a
    .word 0xe123e917
    .word 0xe16c9916
    .word 0xe1b54911
    .word 0xe1fdc90f
    .word 0xe246490b
    .word 0xe28e990a
    .word 0xe2d6e905
    .word 0xe31f1902
    .word 0xe3672901
    .word 0xe3af28fe
    .word 0xe3f718fa
    .word 0xe43ee8f8
    .word 0xe486a8f5
    .word 0xe4ce48f3
    .word 0xe515d8f0
    .word 0xe55d58ec
    .word 0xe5a4b8ea
    .word 0xe5ec08e7
    .word 0xe63338e5
    .word 0xe67a58e3
    .word 0xe6c168df
    .word 0xe70868db
    .word 0xe74f38db
    .word 0xe79608d7
    .word 0xe7dcb8d4
    .word 0xe82358d2
    .word 0xe869e8ce
    .word 0xe8b058cc
    .word 0xe8f6b8ca
    .word 0xe93d08c6
    .word 0xe98338c4
    .word 0xe9c958c1
    .word 0xea0f68be
    .word 0xea5558bc
    .word 0xea9b38b9
    .word 0xeae108b6
    .word 0xeb26b8b5
    .word 0xeb6c58b2
    .word 0xebb1e8af
    .word 0xebf768ac
    .word 0xec3cc8aa
    .word 0xec8218a8
    .word 0xecc758a4
    .word 0xed0c78a3
    .word 0xed5188a1
    .word 0xed96889f
    .word 0xeddb789b
    .word 0xee205898
    .word 0xee651896
    .word 0xeea9c893
    .word 0xeeee6891
    .word 0xef32e88f
    .word 0xef77688c
    .word 0xefbbc889
    .word 0xf0000888
    .word 0xf0444885
    .word 0xf0887882
    .word 0xf0cc8880
    .word 0xf110887e
    .word 0xf154787b
    .word 0xf198487a
    .word 0xf1dc1876
    .word 0xf21fc875
    .word 0xf2636873
    .word 0xf2a6f870
    .word 0xf2ea786d
    .word 0xf32dd86c
    .word 0xf3713868
    .word 0xf3b47867
    .word 0xf3f7a864
    .word 0xf43ac862
    .word 0xf47dd85f
    .word 0xf4c0d85c
    .word 0xf503b85b
    .word 0xf5468859
    .word 0xf5895856
    .word 0xf5cc0853
    .word 0xf60ea851
    .word 0xf6512850
    .word 0xf693a84d
    .word 0xf6d6184a
    .word 0xf7186849
    .word 0xf75aa848
    .word 0xf79ce844
    .word 0xf7df0842
    .word 0xf8211840
    .word 0xf863183d
    .word 0xf8a5083b
    .word 0xf8e6d83a
    .word 0xf928a837
    .word 0xf96a6834
    .word 0xf9ac0833
    .word 0xf9eda830
    .word 0xfa2f282e
    .word 0xfa70982d
    .word 0xfab1f82b
    .word 0xfaf3482a
    .word 0xfb349826
    .word 0xfb75c823
    .word 0xfbb6e821
    .word 0xfbf7e821
    .word 0xfc38e81f
    .word 0xfc79d81c
    .word 0xfcbab819
    .word 0xfcfb8817
    .word 0xfd3c3816
    .word 0xfd7ce813
    .word 0xfdbd8811
    .word 0xfdfe0810
    .word 0xfe3e880d
    .word 0xfe7ee80c
    .word 0xfebf4809
    .word 0xfeff8808
    .word 0xff3fc805
    .word 0xff7fe804
    .word 0xffc007ff
