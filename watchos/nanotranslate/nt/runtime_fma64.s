	.text
	.align	2
	.arm
	.type	round_pack, %function
round_pack:
	@ args = 24, pretend = 8, frame = 24
	@ frame_needed = 0, uses_anonymous_args = 0
	sub	sp, sp, #8
	push	{r4, r5, r6, r7, r8, r9, r10, fp, lr}
	mov	r4, r2
	mov	r7, r3
	mov	r6, r0
	sub	sp, sp, #28
	strd	r2, [sp, #64]
	orrs	r2, r4, r7
	ldr	r2, [sp, #84]
	str	r1, [sp, #4]
	lsr	r0, r2, #22
	mov	r5, #0
	ldr	r3, [sp, #80]
	ldr	lr, [sp, #72]
	ldr	r2, [sp, #76]
	and	r0, r0, #3
	lsl	r1, r6, #31
	beq	.L2
	cmp	r7, r5
	beq	.L3
	clz	ip, r7
	sub	r3, r3, ip
	add	r3, r3, #1136
	add	r3, r3, #14
	cmp	r3, r5
	rsbgt	ip, ip, #75
	ble	.L4
.L5:
	cmp	ip, #63
	ble	.L6
	sub	r8, ip, #64
	rsb	r9, ip, #96
	lsr	r10, r4, r8
	orr	r10, r10, r7, lsl r9
	str	r9, [sp, #16]
	sub	r9, ip, #96
	mov	fp, r8
	str	r9, [sp, #20]
	lsr	r8, r7, r8
	orr	r9, r10, r7, lsr r9
	cmp	ip, #64
	str	r9, [sp, #12]
	str	r8, [sp, #8]
	beq	.L85
	rsb	r8, ip, #128
	rsb	r9, ip, #96
	lsl	r7, r7, r8
	sub	r10, ip, #96
	orr	r7, r7, r4, lsl r9
	orr	r7, r7, r4, lsr r10
	orr	ip, r7, r2, lsr fp
	lsr	r7, lr, fp
	ldr	fp, [sp, #16]
	orr	r7, r7, r2, lsl fp
	ldr	fp, [sp, #20]
	orr	r7, r7, r2, lsr fp
	lsl	r2, r2, r8
	orr	r2, r2, lr, lsl r9
	orr	r2, r2, lr, lsr r10
	orr	r7, r7, r4, lsl r8
	lsl	lr, lr, r8
	b	.L23
.L2:
	cmp	r2, #0
	beq	.L7
	clz	ip, r2
	sub	r3, r3, ip
	add	r3, r3, #1072
	add	r3, r3, #14
	cmp	r3, #0
	add	r8, ip, #64
	ble	.L8
	cmp	r8, #74
	rsb	ip, r8, #75
	ble	.L6
	cmp	r8, #75
	beq	.L79
.L43:
	rsb	ip, ip, #0
	sub	r4, ip, #32
	lsl	r2, r2, ip
	orr	r2, r2, lr, lsl r4
	rsb	r4, ip, #32
	orr	r2, r2, lr, lsr r4
	lsl	lr, lr, ip
.L79:
	lsrs	r7, r2, #21
	mov	ip, r3
	asr	r4, r3, #31
	beq	.L38
.L30:
	adds	ip, r3, #1
	lsr	lr, lr, #1
	orr	lr, lr, r2, lsl #31
	adc	r4, r4, #0
	lsr	r2, r2, #1
.L38:
	mov	r3, #0
	ldr	r7, .L91
	cmp	r7, ip
	sbcs	r3, r3, r4
	bcs	.L32
	cmp	r0, #0
	beq	.L31
.L80:
	eor	r2, r6, #1
.L35:
	cmp	r0, #1
	movne	r2, #0
	andeq	r2, r2, #1
	cmp	r2, #0
	bne	.L31
	cmp	r0, #2
	movne	r6, #0
	andeq	r6, r6, #1
	cmp	r6, #0
	beq	.L39
.L31:
	orr	r1, r1, #2130706432
	orr	r1, r1, #15728640
.L1:
	mov	r0, r5
	add	sp, sp, #28
	@ sp needed
	pop	{r4, r5, r6, r7, r8, r9, r10, fp, lr}
	add	sp, sp, #8
	bx	lr
.L7:
	clz	ip, lr
	sub	r3, r3, ip
	add	r3, r3, #1040
	add	r3, r3, #14
	cmp	r3, #0
	add	r8, ip, #96
	rsbgt	ip, r8, #75
	bgt	.L43
.L8:
	ldr	ip, [sp, #84]
	tst	ip, #16777216
	bne	.L1
	rsb	ip, r3, #76
	sub	ip, ip, r8
	cmp	ip, #0
	bgt	.L14
	rsbne	ip, ip, #0
	lslne	r2, r2, ip
	subne	r3, ip, #32
	orrne	r2, r2, lr, lsl r3
	lslne	r5, lr, ip
	rsbne	ip, ip, #32
	orrne	r2, r2, lr, lsr ip
	moveq	r5, lr
	orr	r1, r2, r1
	b	.L1
.L3:
	clz	ip, r4
	sub	r3, r3, ip
	add	r3, r3, #1104
	add	r3, r3, #14
	cmp	r3, #0
	add	ip, ip, #32
	rsbgt	ip, ip, #75
	ble	.L4
.L6:
	rsb	r8, ip, #64
	rsb	r9, ip, #32
	lsl	r7, r7, r8
	lsr	r10, lr, ip
	orr	r10, r10, r2, lsl r9
	orr	r7, r7, r4, lsl r9
	str	r9, [sp, #16]
	sub	r9, ip, #32
	orr	r9, r10, r2, lsr r9
	mov	fp, r8
	orr	r8, r9, r4, lsl r8
	str	r8, [sp, #12]
	sub	r8, ip, #32
	orr	r7, r7, r4, lsr r8
	orr	ip, r7, r2, lsr ip
	str	ip, [sp, #8]
.L21:
	lsl	ip, r2, fp
	ldr	r2, [sp, #16]
	lsl	r7, lr, fp
	orr	ip, ip, lr, lsl r2
	orr	ip, ip, lr, lsr r8
	mov	lr, #0
	mov	r2, lr
.L23:
	adds	r7, r7, r7
	orr	r7, r7, lr
	adc	lr, ip, ip
	orr	r2, lr, r2
	orrs	r7, r7, r2
	movne	r2, #1
	moveq	r2, #0
	lsr	lr, ip, #31
	orrs	ip, r2, ip, lsr #31
	bne	.L86
	cmp	r3, #0
	bgt	.L87
.L29:
	ldr	r3, [sp, #8]
	ldr	r5, [sp, #12]
	orr	r1, r3, r1
	b	.L1
.L4:
	ldr	r8, [sp, #84]
	tst	r8, #16777216
	rsbeq	r8, r3, #76
	subeq	ip, r8, ip
	bne	.L1
.L14:
	cmp	ip, #128
	ble	.L88
	cmp	r0, #1
	beq	.L40
	cmp	r0, #2
	beq	.L52
	cmp	r0, #0
	bne	.L1
.L41:
	mov	r3, #0
	str	r3, [sp, #12]
	str	r3, [sp, #8]
	b	.L29
.L54:
	mov	r2, #0
	str	r2, [sp, #12]
.L26:
	ldr	r2, [sp, #12]
	ldr	ip, [sp, #8]
	ldr	lr, [sp, #4]
	adds	r2, r6, r2
	adc	ip, ip, lr
	cmp	r3, #0
	str	ip, [sp, #8]
	str	r2, [sp, #12]
	ble	.L29
	asr	r2, r3, #31
	lsrs	lr, ip, #21
	mov	r4, r2
	mov	ip, r3
	bne	.L51
.L83:
	ldr	r3, .L91
	cmp	r3, ip
	sbcs	lr, lr, r2
	bcc	.L80
	ldr	lr, [sp, #12]
	ldr	r2, [sp, #8]
.L32:
	subs	ip, ip, #1
	add	ip, r2, ip, lsl #20
	mov	r5, lr
	orr	r1, ip, r1
	b	.L1
.L86:
	cmp	r0, #1
	beq	.L25
	cmp	r0, #2
	beq	.L26
	cmp	r0, #0
	beq	.L44
	cmp	r3, #0
	ble	.L29
	ldr	ip, [sp, #8]
	asr	r2, r3, #31
	lsrs	lr, ip, #21
	mov	r4, r2
	mov	ip, r3
	beq	.L83
.L51:
	ldr	lr, [sp, #12]
	ldr	r2, [sp, #8]
	b	.L30
.L53:
	mov	r2, #0
	str	r2, [sp, #12]
.L25:
	ldr	ip, [sp, #12]
	eor	r2, r6, #1
	adds	ip, r2, ip
	ldmib	sp, {r4, lr}
	adc	lr, lr, r4
	cmp	r3, #0
	str	lr, [sp, #8]
	str	ip, [sp, #12]
	ble	.L29
	ldr	r8, [sp, #8]
	asr	lr, r3, #31
	lsrs	r7, r8, #21
	mov	ip, r3
	mov	r4, lr
	bne	.L51
	ldr	r3, .L91
	cmp	r3, ip
	sbcs	r7, r7, lr
	bcc	.L35
	mov	r2, r8
	ldr	lr, [sp, #12]
	b	.L32
.L88:
	bne	.L5
	adds	r4, r4, r4
	adc	ip, r7, r7
	orr	r2, ip, r2
	orr	r4, r4, lr
	orrs	r4, r4, r2
	mov	ip, #0
	movne	r2, #1
	moveq	r2, #0
	str	ip, [sp, #8]
	orrs	ip, r2, r7, lsr #31
	lsr	lr, r7, #31
	str	ip, [sp, #12]
	beq	.L29
	cmp	r0, #1
	beq	.L53
	cmp	r0, #2
	beq	.L54
	cmp	r0, #0
	bne	.L41
	str	r0, [sp, #12]
.L44:
	orrs	ip, lr, #0
	beq	.L89
	orrs	ip, r2, #0
	bne	.L90
	ldr	ip, [sp, #12]
	ldr	lr, [sp, #8]
	adds	ip, ip, #1
	adc	r7, lr, #0
	bic	r8, ip, #1
	cmp	r3, #0
	str	r7, [sp, #8]
	str	r8, [sp, #12]
	ble	.L29
	lsrs	ip, r7, #21
	asr	lr, r3, #31
	mov	ip, r3
	mov	r4, lr
	bne	.L51
	ldr	r3, .L91
	cmp	r3, ip
	sbcs	lr, r2, lr
	bcc	.L31
.L81:
	mov	lr, r8
	mov	r2, r7
	b	.L32
.L39:
	ldr	r3, .L91+4
	mvn	r5, #0
	orr	r1, r1, r3
	b	.L1
.L89:
	cmp	r3, #0
	ble	.L29
	ldr	r7, [sp, #8]
	mov	ip, r3
	lsrs	r2, r7, #21
	asr	r2, r3, #31
	mov	r4, r2
	bne	.L51
	ldr	r3, .L91
	cmp	r3, ip
	sbcs	r2, lr, r2
	bcc	.L31
	mov	r2, r7
	ldr	lr, [sp, #12]
	b	.L32
.L87:
	ldr	lr, [sp, #12]
	ldr	r2, [sp, #8]
	b	.L79
.L40:
	ldr	r3, [sp, #4]
	str	r3, [sp, #8]
	eor	r3, r6, #1
	str	r3, [sp, #12]
	b	.L29
.L52:
	ldr	r3, [sp, #4]
	str	r6, [sp, #12]
	str	r3, [sp, #8]
	b	.L29
.L90:
	ldr	r2, [sp, #12]
	ldr	ip, [sp, #8]
	adds	r2, r2, #1
	adc	r7, ip, #0
	cmp	r3, #0
	mov	r8, r2
	str	r7, [sp, #8]
	str	r2, [sp, #12]
	ble	.L29
	asr	r2, r3, #31
	lsrs	lr, r7, #21
	mov	ip, r3
	mov	r4, r2
	bne	.L51
	ldr	r3, .L91
	cmp	r3, ip
	sbcs	lr, lr, r2
	bcc	.L31
	b	.L81
.L85:
	mvn	ip, #31
	mov	fp, #0
	mov	r8, #32
	str	ip, [sp, #16]
	b	.L21
.L92:
	.align	2
.L91:
	.word	2046
	.word	2146435071
	.size	round_pack, .-round_pack
	.align	2
	.global	nt_fma64_c
	.arm
	.type	nt_fma64_c, %function
nt_fma64_c:
	@ args = 0, pretend = 0, frame = 72
	@ frame_needed = 0, uses_anonymous_args = 0
	push	{r4, r5, r6, r7, r8, r9, r10, fp, lr}
	mov	r4, r1
	mov	r9, r2
	mov	r5, #0
	ldr	r3, [r4, #12]
	tst	r0, #2
	eor	r0, r3, r0, lsl #31
	lsr	r3, r2, #22
	sub	sp, sp, #92
	and	r3, r3, #3
	ldr	ip, [r1]
	ldr	r1, [r1, #4]
	ldr	lr, [r4, #8]
	str	r3, [sp, #32]
	ldr	r3, .L350
	addne	r1, r1, #-2147483648
	tst	r9, #16777216
	ldr	r8, [r4, #16]
	ldr	r2, [r4, #20]
	str	lr, [sp, #24]
	and	r3, r1, r3
	str	r5, [sp, #20]
	beq	.L95
	orrs	r6, r3, r5
	bne	.L97
	bic	r6, r1, #-16777216
	bic	r6, r6, #15728640
	orrs	r6, ip, r6
	movne	ip, r3
	andne	r1, r1, #-2147483648
.L97:
	mov	r7, #0
	ldr	r6, .L350
	str	r7, [sp, #36]
	ands	r10, r0, r6
	str	r10, [sp, #28]
	and	fp, r2, r6
	bne	.L99
	bic	r7, r0, #-16777216
	bic	r7, r7, #15728640
	orrs	r7, lr, r7
	beq	.L316
	ldr	r7, [sp, #28]
	and	r0, r0, #-2147483648
	orrs	lr, r7, fp
	beq	.L104
	bic	lr, r2, #-2147483648
	cmp	lr, r6
	cmpeq	r8, r7
	beq	.L317
.L105:
	mov	r7, #0
	ldr	r6, .L350
	cmp	r3, r6
	cmpeq	r5, r7
	beq	.L131
	bics	r5, r6, r2
	beq	.L318
	cmp	lr, r6
	cmpeq	r8, r7
	eor	r2, r2, r0
	and	r3, r2, #-2147483648
	str	r3, [sp, #24]
	and	r3, r1, #-2147483648
	str	r7, [sp, #28]
	str	r3, [sp, #20]
	beq	.L164
.L110:
	ldr	r3, .L350
	bic	r5, r1, #-2147483648
	cmp	r5, r3
	cmpeq	ip, #0
	beq	.L189
.L191:
	orrs	r5, ip, r5
	bne	.L189
	ldrd	r2, [sp, #24]
	ldr	r1, [sp, #20]
	cmp	r2, r1
	cmpeq	r7, r3
	beq	.L256
.L306:
	ldr	r3, [sp, #32]
	mov	ip, #0
	sub	r1, r3, #2
	clz	r1, r1
	lsr	r1, r1, #5
	lsl	r1, r1, #31
	b	.L189
.L99:
	orrs	r7, fp, #0
	beq	.L319
.L95:
	ldr	r6, .L350
	bic	r7, r0, #-2147483648
	cmp	r7, r6
	cmpeq	lr, #0
	beq	.L320
	orrs	r10, lr, r7
	beq	.L321
.L124:
	ldr	r6, .L350
	cmp	r3, r6
	cmpeq	r5, #0
	beq	.L147
	and	r7, r0, r6
	bics	r5, r6, r0
	str	r7, [sp, #28]
	beq	.L322
	bics	r6, r6, r2
	bne	.L153
.L307:
	bic	r7, r2, #-16777216
	bic	r7, r7, #15728640
	orrs	r5, r8, r7
	beq	.L167
	mov	r5, #0
	ldr	r6, .L350
	ldr	r10, [sp, #28]
	cmp	r10, r6
	cmpeq	r5, r5
	beq	.L323
	orrs	r7, r8, r7
	bne	.L236
	b	.L254
.L320:
	bic	r7, r2, #-2147483648
	orrs	r7, r8, r7
	beq	.L324
	cmp	r3, r6
	cmpeq	r5, #0
	beq	.L325
	bics	r5, r6, r2
	and	r5, r2, r6
	beq	.L326
	mov	r7, #0
	eor	r2, r2, r0
	and	r3, r2, #-2147483648
	str	r3, [sp, #24]
	bic	r3, r1, #-2147483648
	cmp	r3, r6
	cmpeq	ip, r7
	beq	.L327
.L169:
	ldr	r3, [sp, #24]
	mov	ip, r7
	orr	r1, r3, #2130706432
	orr	r1, r1, #15728640
	b	.L189
.L316:
	orrs	lr, r10, fp
	bne	.L101
	bic	lr, r2, #-16777216
	bic	lr, lr, #15728640
	orrs	lr, r8, lr
	beq	.L328
	ldr	r8, [sp, #28]
	and	r2, r2, #-2147483648
.L234:
	mov	lr, #0
	ldr	r6, .L350
	cmp	r3, r6
	cmpeq	r5, lr
	bne	.L111
	bic	r6, r1, #-16777216
	bic	r6, r6, #15728640
	orrs	r5, ip, r6
	beq	.L111
	tst	r1, #524288
	beq	.L119
	ldr	r5, [sp, #28]
	cmp	r5, r3
	cmpeq	lr, lr
	bne	.L119
.L120:
	ldr	lr, [sp, #24]
	bic	r3, r0, #-16777216
	bic	r3, r3, #15728640
	orrs	r3, lr, r3
	bne	.L329
.L246:
	mov	r5, #0
.L127:
	ldr	r3, .L350
	bics	r0, r3, r2
	mov	r0, #0
	biceq	r7, r2, #-16777216
	and	r3, r3, r2
	str	r0, [sp, #20]
	biceq	r7, r7, #15728640
	beq	.L159
	cmp	r5, #0
	bne	.L301
.L186:
	orrs	r6, ip, r6
	bne	.L119
	b	.L254
.L319:
	bic	r7, r2, #-16777216
	bic	r7, r7, #15728640
	orrs	r7, r8, r7
	bic	r7, r0, #-2147483648
	beq	.L114
	cmp	r7, r6
	cmpeq	lr, fp
	bne	.L115
	cmp	r3, r6
	cmpeq	r5, fp
	bne	.L255
.L303:
	bic	r3, r1, #-16777216
	bic	r3, r3, #15728640
	orrs	r3, ip, r3
	beq	.L255
	tst	r1, #524288
	beq	.L119
.L301:
	mov	ip, #0
	ldr	r1, .L350+12
	b	.L119
.L147:
	bic	r6, r1, #-16777216
	bic	r6, r6, #15728640
	orrs	r5, ip, r6
	bne	.L151
	bics	r5, r3, r0
	beq	.L152
	bics	r5, r3, r2
	and	r3, r3, r2
	bne	.L153
	bic	r7, r2, #-16777216
	bic	r7, r7, #15728640
	orrs	lr, r8, r7
	beq	.L167
	mov	r0, #0
	orrs	r7, r8, r7
	str	r0, [sp, #20]
	beq	.L254
.L236:
	tst	r2, #524288
	beq	.L254
.L187:
	ldr	r0, .L350
	ldr	lr, [sp, #20]
	cmp	r3, r0
	cmpeq	lr, #0
	beq	.L330
.L254:
	mov	ip, r8
	mov	r1, r2
.L119:
	tst	r9, #33554432
	orreq	r1, r1, #524288
	bne	.L255
	str	ip, [r4]
	str	r1, [r4, #4]
	add	sp, sp, #92
	@ sp needed
	pop	{r4, r5, r6, r7, r8, r9, r10, fp, pc}
.L324:
	cmp	r3, r6
	cmpeq	r5, #0
	beq	.L331
.L255:
	mov	ip, #0
	ldr	r1, .L350+12
.L189:
	str	ip, [r4]
	str	r1, [r4, #4]
	add	sp, sp, #92
	@ sp needed
	pop	{r4, r5, r6, r7, r8, r9, r10, fp, pc}
.L322:
	bic	r5, r0, #-16777216
	bic	r5, r5, #15728640
	orrs	r5, lr, r5
	bne	.L332
	ldr	r5, [sp, #28]
	bics	r5, r5, r2
	beq	.L307
.L153:
	eor	r3, r0, r2
	str	r3, [sp, #48]
	and	r3, r3, #-2147483648
	str	r3, [sp, #24]
	and	r3, r1, #-2147483648
	str	r3, [sp, #20]
	ldr	r3, .L350
	bic	r5, r2, #-2147483648
	mov	r7, #0
	cmp	r5, r3
	cmpeq	r8, #0
	mov	fp, r5
	str	r7, [sp, #28]
	str	r8, [sp, #36]
	beq	.L164
.L146:
	ldr	r3, .L350
	bic	r5, r1, #-2147483648
	cmp	r5, r3
	cmpeq	ip, #0
	beq	.L189
	ldr	r3, [sp, #36]
	orrs	r3, r3, fp
	beq	.L191
	ldr	r6, .L350+4
	ands	r6, r6, r0, lsr #20
	bic	r0, r0, #-16777216
	bic	r0, r0, #15728640
	beq	.L333
	sub	r6, r6, #1072
	str	lr, [sp, #40]
	orr	r0, r0, #1048576
	sub	r6, r6, #3
.L197:
	ldr	lr, .L350+4
	ands	lr, lr, r2, lsr #20
	bic	r2, r2, #-16777216
	bic	r2, r2, #15728640
	bne	.L198
	cmp	r2, #0
	clzeq	r3, r8
	clzne	r3, r2
	addeq	r3, r3, #32
	mov	r10, r3
	sub	r3, r3, #11
	lsl	r2, r2, r3
	sub	fp, r10, #43
	ldr	lr, .L350+8
	orr	r2, r2, r8, lsl fp
	rsb	r10, r10, #43
	sub	lr, lr, r3
	orr	r2, r2, r8, lsr r10
	lsl	r3, r8, r3
.L201:
	add	r6, r6, lr
	ldr	lr, [sp, #40]
	sub	fp, r6, #19
	umull	r8, r6, lr, r3
	umull	r10, lr, lr, r2
	adds	r6, r6, r10
	umull	r3, r10, r0, r3
	str	r10, [sp, #44]
	lsl	r10, r8, #19
	str	r10, [sp, #40]
	mov	r10, #0
	str	fp, [sp, #36]
	adc	fp, r10, r10
	adds	r3, r6, r3
	adc	r6, fp, #0
	ldr	fp, [sp, #44]
	adds	lr, lr, fp
	adc	r10, r10, r10
	umlal	lr, r10, r0, r2
	adds	lr, lr, r6
	adc	r2, r10, #0
	lsl	r2, r2, #19
	lsr	r0, r3, #13
	orr	r2, r2, lr, lsr #13
	orr	r0, r0, lr, lsl #19
	lsl	r6, r3, #19
	orrs	r5, ip, r5
	orr	r6, r6, r8, lsr #13
	str	r0, [sp, #44]
	mov	r8, r2
	bne	.L202
	ldr	r10, [sp, #40]
	str	r6, [sp, #68]
	str	r10, [sp, #64]
	str	r0, [sp, #56]
	ldr	fp, [sp, #36]
	ldrd	r0, [sp, #64]
	stm	sp, {r0, r1}
	ldr	r0, [sp, #48]
	str	r2, [sp, #60]
	mov	r1, #0
	ldrd	r2, [sp, #56]
	str	r9, [sp, #12]
	str	fp, [sp, #8]
	lsr	r0, r0, #31
	bl	round_pack
	mov	ip, r0
	b	.L189
.L318:
	bic	lr, r2, #-16777216
	bic	lr, lr, #15728640
	orrs	lr, r8, lr
	bne	.L236
.L167:
	mov	r7, #0
	eor	r2, r2, r0
	and	r3, r2, #-2147483648
	str	r3, [sp, #24]
	and	r3, r1, #-2147483648
	str	r3, [sp, #20]
	str	r7, [sp, #28]
.L164:
	ldr	r3, .L350
	bic	r2, r1, #-2147483648
	cmp	r2, r3
	cmpeq	ip, #0
	bne	.L169
.L190:
	ldrd	r2, [sp, #24]
	ldr	r0, [sp, #20]
	cmp	r2, r0
	cmpeq	r7, r3
	bne	.L255
	b	.L189
.L321:
	bic	lr, r2, #-2147483648
	cmp	lr, r6
	cmpeq	r8, #0
	bne	.L105
	cmp	r3, r6
	cmpeq	r5, #0
	bne	.L255
	b	.L107
.L101:
	ldr	r7, [sp, #28]
	bic	lr, r2, #-2147483648
	cmp	lr, r6
	cmpeq	r8, r7
	bne	.L105
	ldr	r0, [sp, #28]
	cmp	r3, r6
	cmpeq	r5, r0
	bne	.L255
.L107:
	bic	r6, r1, #-16777216
	bic	r6, r6, #15728640
	orrs	r6, ip, r6
	beq	.L255
	tst	r1, #524288
	movne	r0, #1
	bne	.L173
	b	.L119
.L114:
	cmp	r7, r6
	cmpeq	lr, fp
	beq	.L334
	orrs	r10, lr, r7
	bne	.L124
	cmp	r3, r6
	cmpeq	r5, fp
	movne	r0, #-2147483648
	beq	.L335
.L111:
	mov	r7, #0
	eor	r2, r2, r0
	and	r3, r2, #-2147483648
	str	r3, [sp, #24]
	and	r3, r1, #-2147483648
	str	r3, [sp, #20]
	str	r7, [sp, #28]
	b	.L110
.L104:
	bic	lr, r2, #-16777216
	bic	lr, lr, #15728640
	orrs	lr, r8, lr
	beq	.L336
	cmp	r3, r6
	cmpeq	r5, fp
	and	r2, r2, #-2147483648
	bne	.L111
	bic	r3, r1, #-16777216
	bic	r3, r3, #15728640
	orrs	r3, ip, r3
	bne	.L119
	b	.L111
.L131:
	bic	r6, r1, #-16777216
	bic	r6, r6, #15728640
	orrs	r5, ip, r6
	bne	.L135
	bics	r3, r3, r2
	bne	.L136
	bic	r3, r2, #-16777216
	bic	r3, r3, #15728640
	orrs	r3, r8, r3
	beq	.L167
	tst	r2, #524288
	beq	.L254
	b	.L186
.L335:
	bic	r6, r1, #-16777216
	bic	r6, r6, #15728640
	orrs	r3, ip, r6
	moveq	r0, #-2147483648
	biceq	lr, r2, #-2147483648
	beq	.L136
	mov	r0, #-2147483648
	str	fp, [sp, #24]
.L151:
	tst	r1, #524288
	beq	.L119
	ldr	lr, .L350
	bics	lr, lr, r0
	beq	.L120
.L245:
	mov	r0, #0
.L173:
	ldr	r3, .L350
	bics	lr, r3, r2
	mov	lr, #0
	and	r3, r3, r2
	str	lr, [sp, #20]
	beq	.L174
	ldr	r3, .L350+12
	cmp	r0, lr
	movne	ip, lr
	movne	r1, r3
	b	.L119
.L336:
	cmp	r3, r6
	cmpeq	r5, fp
	beq	.L109
.L238:
	eor	r3, r2, r0
	str	r3, [sp, #24]
	and	r3, r1, #-2147483648
	mov	r7, r8
	str	fp, [sp, #28]
	str	r3, [sp, #20]
	b	.L110
.L328:
	cmp	r3, r6
	cmpeq	r5, fp
	bne	.L111
	bic	r6, r1, #-16777216
	bic	r6, r6, #15728640
	orrs	r6, ip, r6
	biceq	lr, r2, #-2147483648
	beq	.L136
.L135:
	tst	r1, #524288
	bne	.L245
	b	.L119
.L333:
	cmp	r0, #0
	clzeq	r3, lr
	clzne	r3, r0
	addeq	r3, r3, #32
	ldr	r6, .L350+8
	sub	r10, r3, #11
	lsl	r0, r0, r10
	sub	r6, r6, r10
	lsl	r10, lr, r10
	str	r10, [sp, #40]
	sub	r10, r3, #43
	orr	r0, r0, lr, lsl r10
	rsb	r3, r3, #43
	orr	r0, r0, lr, lsr r3
	b	.L197
.L317:
	cmp	r3, r6
	cmpeq	r5, r7
	bne	.L255
	b	.L107
.L334:
	cmp	r3, r6
	cmpeq	r5, fp
	bne	.L255
	b	.L303
.L256:
	ldr	ip, [sp, #28]
	ldr	r1, [sp, #20]
	b	.L189
.L115:
	orrs	r8, lr, r7
	and	r2, r2, #-2147483648
	mov	r8, fp
	beq	.L234
	cmp	r3, r6
	cmpeq	r5, fp
	beq	.L141
	ldr	r5, [sp, #28]
	cmp	r5, r6
	cmpeq	fp, fp
	beq	.L337
	eor	r3, r2, r0
	str	r3, [sp, #48]
	and	r3, r3, #-2147483648
	str	r3, [sp, #24]
	and	r3, r1, #-2147483648
	mov	r7, fp
	str	fp, [sp, #28]
	str	r3, [sp, #20]
	b	.L146
.L326:
	bic	r7, r2, #-16777216
	bic	r7, r7, #15728640
	orrs	r6, r8, r7
	beq	.L338
	mov	r5, #0
.L159:
	orrs	r7, r8, r7
	beq	.L179
	tst	r2, #524288
	beq	.L254
.L179:
	cmp	r5, #0
	bne	.L301
	ldr	r0, .L350
	ldr	lr, [sp, #20]
	cmp	r3, r0
	cmpeq	lr, r5
	bne	.L254
	bic	r3, r1, #-16777216
	bic	r3, r3, #15728640
	orrs	r3, ip, r3
	bne	.L119
	b	.L254
.L331:
	bic	r6, r1, #-16777216
	bic	r6, r6, #15728640
	orrs	r3, ip, r6
	beq	.L255
	tst	r1, #524288
	movne	r5, #1
	bne	.L127
	b	.L119
.L327:
	and	r3, r1, #-2147483648
	str	r7, [sp, #28]
	str	r3, [sp, #20]
	b	.L190
.L325:
	bic	r6, r1, #-16777216
	bic	r6, r6, #15728640
	orrs	r5, ip, r6
	bne	.L241
.L155:
	ldr	r5, .L350
	bics	r7, r5, r2
	beq	.L339
	mov	r7, #0
	eor	r0, r0, r2
	and	r0, r0, #-2147483648
	str	r0, [sp, #24]
	ldr	r0, [sp, #20]
	str	r7, [sp, #28]
	cmp	r3, r5
	cmpeq	r0, r7
	and	r3, r1, #-2147483648
	str	r3, [sp, #20]
	beq	.L190
	bic	r2, r2, #-2147483648
	cmp	r2, r5
	cmpeq	r8, r7
	bne	.L189
	b	.L190
.L198:
	sub	lr, lr, #1072
	mov	r3, r8
	orr	r2, r2, #1048576
	sub	lr, lr, #3
	b	.L201
.L202:
	ldr	r0, .L350+4
	ands	r0, r0, r1, lsr #20
	bic	r1, r1, #-16777216
	bic	r1, r1, #15728640
	bne	.L203
	cmp	r1, #0
	clzeq	lr, ip
	clzne	lr, r1
	addeq	lr, lr, #32
	sub	r3, lr, #11
	lsl	r1, r1, r3
	sub	r5, lr, #43
	ldr	r0, .L350+8
	orr	r1, r1, ip, lsl r5
	rsb	lr, lr, #43
	sub	r0, r0, r3
	orr	r1, r1, ip, lsr lr
	lsl	r3, ip, r3
.L206:
	sub	lr, r0, #72
	ldr	r0, [sp, #36]
	lsl	r1, r1, #8
	cmp	r0, lr
	orr	r1, r1, r3, lsr #24
	lsl	r5, r3, #8
	blt	.L207
	beq	.L340
	ldr	r3, [sp, #36]
	sub	r3, r3, lr
	cmp	r3, #127
	bgt	.L341
	cmp	r3, #63
	bgt	.L342
	ldr	r0, [sp, #28]
	ldr	ip, [sp, #24]
	ldr	lr, [sp, #20]
	cmp	ip, lr
	cmpeq	r7, r0
	rsb	r0, r3, #32
	mov	r7, r0
	rsb	ip, r3, #64
	lsl	lr, r1, ip
	orr	lr, lr, r5, lsl r0
	lsr	r0, r5, r3
	orr	r0, r0, r1, lsl r7
	sub	r7, r3, #32
	lsl	ip, r5, ip
	orr	lr, lr, r5, lsr r7
	orr	r0, r0, r1, lsr r7
	lsr	r3, r1, r3
	beq	.L343
	ldr	r5, [sp, #44]
	cmp	r5, r0
	sbcs	r1, r2, r3
	bcs	.L214
	subs	r0, r0, r5
	sbc	r3, r3, r2
.L229:
	ldr	r2, [sp, #40]
	subs	ip, ip, r2
	ldr	r2, [sp, #20]
	sbc	r7, lr, r6
	sbcs	lr, lr, r6
	str	r2, [sp, #24]
	movcc	r2, #1
	movcs	r2, #0
	subs	r5, r0, r2
	sbc	r1, r3, #0
.L215:
	orrs	r3, r5, r1
	bne	.L224
.L211:
	orrs	r3, ip, r7
	movne	r5, #0
	movne	r1, r5
	beq	.L306
.L224:
	str	ip, [sp, #80]
	str	r7, [sp, #84]
	str	r1, [sp, #76]
	ldr	r2, [sp, #36]
	ldrd	r0, [sp, #80]
	stm	sp, {r0, r1}
	ldr	r0, [sp, #24]
	str	r5, [sp, #72]
	str	r2, [sp, #8]
	mov	r1, #0
	ldrd	r2, [sp, #72]
	str	r9, [sp, #12]
	lsr	r0, r0, #31
	bl	round_pack
	mov	ip, r0
	b	.L189
.L338:
	eor	r3, r2, r0
	str	r3, [sp, #24]
	bic	r3, r1, #-2147483648
	cmp	r3, r5
	cmpeq	ip, #0
	eor	r7, r8, lr
	bne	.L169
.L304:
	mov	r3, #0
	str	r3, [sp, #28]
	and	r3, r1, #-2147483648
	str	r3, [sp, #20]
	b	.L190
.L332:
	tst	r0, #524288
	beq	.L144
	bics	lr, r7, r2
	beq	.L344
.L176:
	ldr	r2, .L350
	ldr	lr, [sp, #20]
	cmp	r3, r2
	cmpeq	lr, #0
	beq	.L177
.L300:
	mov	r1, r0
	ldr	ip, [sp, #24]
	b	.L119
.L136:
	mov	r7, #0
	eor	r2, r2, r0
	and	r3, r2, #-2147483648
	str	r3, [sp, #24]
	ldr	r3, .L350
	str	r7, [sp, #28]
	cmp	lr, r3
	cmpeq	r8, r7
	and	r3, r1, #-2147483648
	str	r3, [sp, #20]
	bne	.L110
	b	.L164
.L337:
	bic	r5, r0, #-16777216
	bic	r5, r5, #15728640
	orrs	r5, lr, r5
	beq	.L153
	and	r2, r0, #524288
	orrs	r2, fp, r2
	bne	.L176
.L144:
	mov	ip, lr
	mov	r1, r0
	b	.L119
.L241:
	tst	r1, #524288
	bne	.L246
	b	.L119
.L207:
	ldr	r3, [sp, #36]
	sub	r3, lr, r3
	cmp	r3, #127
	bgt	.L345
	cmp	r3, #63
	bgt	.L346
	rsb	ip, r3, #32
	mov	fp, ip
	ldr	r10, [sp, #40]
	rsb	r8, r3, #64
	lsr	r0, r10, r3
	orr	r0, r0, r6, lsl ip
	str	ip, [sp, #36]
	lsl	ip, r6, r8
	orr	ip, ip, r10, lsl fp
	str	fp, [sp, #52]
	sub	fp, r3, #32
	orr	r0, r0, r6, lsr fp
	str	fp, [sp, #48]
	ldr	fp, [sp, #44]
	orr	r0, r0, fp, lsl r8
	str	r0, [sp, #40]
	sub	r0, r3, #32
	orr	ip, ip, r10, lsr r0
	orrs	ip, ip, r10, lsl r8
	ldr	r10, [sp, #40]
	str	r0, [sp, #44]
	orrne	r10, r10, #1
	ldr	r0, [sp, #20]
	ldr	ip, [sp, #24]
	str	r10, [sp, #40]
	ldr	r10, [sp, #28]
	lsl	r8, r2, r8
	cmp	ip, r0
	cmpeq	r7, r10
	ldr	r7, [sp, #52]
	ldr	r0, [sp, #44]
	orr	r8, r8, fp, lsl r7
	orr	r8, r8, fp, lsr r0
	lsr	r0, fp, r3
	ldr	fp, [sp, #48]
	orr	r0, r0, r2, lsl r7
	orr	r6, r8, r6, lsr r3
	orr	r0, r0, r2, lsr fp
	lsr	r3, r2, r3
	beq	.L347
	cmp	r0, r5
	sbcs	r2, r3, r1
	bcs	.L228
	mov	ip, #0
	subs	r0, r5, r0
	str	lr, [sp, #36]
	sbc	r3, r1, r3
	mov	lr, ip
	b	.L229
.L203:
	sub	r0, r0, #1072
	mov	r3, ip
	orr	r1, r1, #1048576
	sub	r0, r0, #3
	b	.L206
.L141:
	bic	r6, r1, #-16777216
	bic	r6, r6, #15728640
	orrs	r5, ip, r6
	bne	.L151
	ldr	r5, [sp, #28]
	cmp	r5, r3
	cmpeq	fp, fp
	bne	.L153
.L152:
	bic	r3, r0, #-16777216
	bic	r3, r3, #15728640
	orrs	r3, lr, r3
	beq	.L243
	tst	r0, #524288
	beq	.L144
.L309:
	ldr	lr, .L350
	bics	r3, lr, r2
	mov	r3, #0
	biceq	r7, r2, #-16777216
	str	r3, [sp, #20]
	biceq	r7, r7, #15728640
	and	r3, r2, lr
	beq	.L157
	mov	r3, lr
	b	.L176
.L109:
	bic	r3, r1, #-16777216
	bic	r3, r3, #15728640
	orrs	r3, ip, r3
	beq	.L238
	b	.L119
.L323:
	bic	r6, r0, #-16777216
	bic	r6, r6, #15728640
	orrs	r6, lr, r6
	beq	.L159
	tst	r0, #524288
	beq	.L144
.L157:
	orrs	r7, r8, r7
	beq	.L176
.L311:
	tst	r2, #524288
	beq	.L254
	b	.L176
.L177:
	bic	r3, r1, #-16777216
	bic	r3, r3, #15728640
	orrs	r3, ip, r3
	bne	.L119
	b	.L300
.L345:
	ldr	r0, [sp, #40]
	ldr	r3, [sp, #44]
	orr	r2, r2, r6
	orr	r3, r3, r0
	orrs	r3, r3, r2
	ldr	r0, [sp, #24]
	ldr	r3, [sp, #28]
	ldr	r2, [sp, #20]
	movne	ip, #1
	moveq	ip, #0
	cmp	r0, r2
	cmpeq	r7, r3
	mov	r7, #0
	beq	.L263
	orrs	r3, r5, r1
	beq	.L262
	subs	r3, r5, ip
	rsb	r7, ip, #0
	mov	r5, r3
	mov	ip, r7
	str	lr, [sp, #36]
	str	r2, [sp, #24]
	sbc	r1, r1, #0
	b	.L224
.L340:
	ldr	r3, [sp, #28]
	ldr	r0, [sp, #24]
	ldr	ip, [sp, #20]
	cmp	r0, ip
	cmpeq	r7, r3
	beq	.L209
	ldr	r0, [sp, #44]
	cmp	r0, r5
	sbcs	r3, r2, r1
	bcc	.L210
	cmp	r1, r2
	cmpeq	r5, r0
	beq	.L305
	ldr	r3, [sp, #44]
	mov	r7, r6
	subs	r0, r3, r5
	mov	r5, r0
	ldr	ip, [sp, #40]
	sbc	r1, r2, r1
	b	.L224
.L344:
	bic	lr, r2, #-16777216
	bic	lr, lr, #15728640
	orrs	lr, r8, lr
	beq	.L176
	b	.L311
.L214:
	ldr	r5, [sp, #44]
	cmp	r2, r3
	cmpeq	r5, r0
	beq	.L231
	ldr	r1, [sp, #40]
	subs	ip, r1, ip
	sbc	r7, r6, lr
	sbcs	lr, r6, lr
	movcc	r1, #1
	movcs	r1, #0
	adds	r1, r1, r0
	adc	r3, r3, #0
	subs	r5, r5, r1
	sbc	r1, r2, r3
	b	.L215
.L329:
	tst	r0, #524288
	beq	.L300
	b	.L309
.L341:
	orrs	r1, r5, r1
	add	r0, sp, #20
	ldm	r0, {r0, r1, r3}
	mov	lr, #0
	movne	ip, #1
	moveq	ip, #0
	cmp	r1, r0
	cmpeq	r7, r3
	movne	r0, lr
	movne	r3, lr
	bne	.L214
	ldr	r3, [sp, #40]
	mov	r1, r2
	adds	ip, r3, ip
	ldr	r5, [sp, #44]
	adc	r7, r6, #0
	b	.L215
.L346:
	cmp	r3, #64
	beq	.L226
	ldr	r10, [sp, #44]
	ldr	ip, [sp, #40]
	rsb	r0, r3, #128
	orr	ip, ip, r10, lsl r0
	str	ip, [sp, #40]
	lsl	r0, r2, r0
	rsb	ip, r3, #96
	orr	r0, r0, r10, lsl ip
	sub	fp, r3, #96
	sub	r8, r3, #64
	orr	r0, r0, r10, lsr fp
	lsr	ip, r10, r8
	orr	r6, r0, r6
	rsb	r0, r3, #96
	orr	ip, ip, r2, lsl r0
	orr	r3, ip, r2, lsr fp
	lsr	r8, r2, r8
	str	r3, [sp, #44]
.L226:
	ldr	r3, [sp, #40]
	ldr	ip, [sp, #44]
	orrs	r3, r3, r6
	ldr	r0, [sp, #24]
	ldr	r3, [sp, #28]
	ldr	r2, [sp, #20]
	orrne	ip, ip, #1
	cmp	r0, r2
	cmpeq	r7, r3
	mov	r7, r8
	beq	.L263
	orrs	r3, r5, r1
	str	lr, [sp, #36]
	beq	.L211
	str	r2, [sp, #24]
	rsbs	r2, ip, #0
	rsc	r3, r8, #0
	orrs	r7, ip, r7
	mov	r7, r3
	movne	r3, #1
	moveq	r3, #0
	subs	r3, r5, r3
	mov	ip, r2
	mov	r5, r3
	sbc	r1, r1, #0
	b	.L224
.L263:
	str	lr, [sp, #36]
	b	.L215
.L347:
	adds	r0, r5, r0
	mov	r5, r0
	mov	r7, r6
	ldr	ip, [sp, #40]
	adc	r1, r1, r3
	str	lr, [sp, #36]
	b	.L215
.L342:
	cmp	r3, #64
	beq	.L259
	rsb	r0, r3, #128
	sub	r10, r3, #64
	lsl	ip, r1, r0
	lsl	lr, r5, r0
	lsr	r8, r5, r10
	rsb	r0, r3, #96
	orr	ip, ip, r5, lsl r0
	orr	r8, r8, r1, lsl r0
	sub	r0, r3, #96
	orr	ip, ip, r5, lsr r0
	orr	r5, r8, r1, lsr r0
	lsr	r1, r1, r10
.L217:
	orrs	r3, lr, ip
	ldr	r0, [sp, #24]
	ldr	r3, [sp, #28]
	ldr	lr, [sp, #20]
	moveq	ip, r5
	orrne	ip, r5, #1
	cmp	r0, lr
	cmpeq	r7, r3
	movne	r0, #0
	mov	lr, r1
	movne	r3, r0
	bne	.L214
	ldr	r3, [sp, #40]
	adds	ip, r3, ip
	adcs	r7, r6, r1
	mov	r3, #0
	movcs	r3, #1
	ldr	r1, [sp, #44]
	adds	r5, r3, r1
	adc	r1, r2, #0
	b	.L215
.L210:
	mov	ip, #0
	ldr	r3, [sp, #44]
	mov	lr, ip
	subs	r0, r5, r3
	sbc	r3, r1, r2
	b	.L229
.L209:
	ldr	r3, [sp, #44]
	mov	r7, r6
	adds	r3, r5, r3
	mov	r5, r3
	ldr	ip, [sp, #40]
	adc	r1, r1, r2
	b	.L215
.L262:
	str	lr, [sp, #36]
	b	.L211
.L231:
	ldr	r3, [sp, #40]
	cmp	r3, ip
	sbcs	r3, r6, lr
	ldr	r3, [sp, #40]
	bcs	.L348
	mov	r5, #0
	subs	ip, ip, r3
	ldr	r3, [sp, #20]
	mov	r1, r5
	sbc	r7, lr, r6
	str	r3, [sp, #24]
	b	.L224
.L351:
	.align	2
.L350:
	.word	2146435072
	.word	2047
	.word	-1074
	.word	2146959360
.L343:
	ldr	r1, [sp, #40]
	adds	ip, r1, ip
	adcs	r7, r6, lr
	mov	r1, #0
	movcs	r1, #1
	ldr	lr, [sp, #44]
	adds	r0, lr, r0
	adc	r3, r3, r2
	adds	r5, r1, r0
	adc	r1, r3, #0
	b	.L215
.L228:
	cmp	r1, r3
	cmpeq	r5, r0
	beq	.L349
	subs	r0, r0, r5
	mov	r5, r0
	mov	r7, r6
	ldr	ip, [sp, #40]
	sbc	r1, r3, r1
	str	lr, [sp, #36]
	b	.L224
.L259:
	mov	lr, #0
	mov	ip, lr
	b	.L217
.L349:
	str	lr, [sp, #36]
.L305:
	mov	r7, r6
	ldr	ip, [sp, #40]
	b	.L211
.L330:
	bic	r6, r1, #-16777216
	bic	r6, r6, #15728640
	b	.L186
.L243:
	mov	r3, r7
	str	lr, [sp, #20]
	b	.L155
.L339:
	bic	r7, r2, #-16777216
	bic	r7, r7, #15728640
	orrs	r7, r8, r7
	bne	.L120
	eor	r3, r0, r2
	eor	r7, lr, r8
	str	r3, [sp, #24]
	b	.L304
.L174:
	bic	lr, r2, #-16777216
	bic	lr, lr, #15728640
	orrs	lr, r8, lr
	bne	.L185
	ldr	r3, .L350+12
	cmp	r0, #0
	movne	ip, #0
	movne	r1, r3
	b	.L119
.L348:
	subs	ip, r3, ip
	sbc	r7, r6, lr
	b	.L211
.L185:
	tst	r2, #524288
	beq	.L254
	cmp	r0, #0
	bne	.L301
	b	.L187
	.size	nt_fma64_c, .-nt_fma64_c
	.text
	.arm
