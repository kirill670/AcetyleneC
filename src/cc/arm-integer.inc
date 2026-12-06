static void symbian_divide(int op)
{
    int uns = op == TOK_UDIV || op == TOK_UMOD;
    int rem = op == '%' || op == TOK_UMOD;
    vpush_helper_func(uns ? TOK___aeabi_uidivmod : TOK___aeabi_idivmod);
    vrott(3);
    gfunc_call(2);
    vpushi(0);
    vtop->r = rem ? REG_IRE2 : REG_IRET;
}

static void symbian_shift(int op)
{
    int value, shift, dst, amount;
    unsigned insn = 0xe1a00000 | ((op == TOK_SHR ? 1 : op == TOK_SAR ? 2 : 0) << 5);
    vswap();
    value = gv(RC_INT);
    vswap();
    if ((vtop->r & (VT_VALMASK | VT_LVAL | VT_SYM)) == VT_CONST) {
        amount = vtop->c.i & 31;
        dst = get_reg_ex(RC_INT, regmask(value));
        if (!amount) insn = 0xe1a00000;
        insn |= amount << 7;
    } else {
        shift = gv(RC_INT);
        vswap();
        value = gv(RC_INT);
        vswap();
        dst = get_reg_ex(RC_INT, two2mask(value,shift));
        insn |= (intr(shift) << 8) | 16;
    }
    o(insn | intr(value) | (intr(dst) << 12));
    vtop--;
    vtop->r = dst;
}

void gen_opi(int op)
{
    unsigned opcode, insn, encoded;
    int lhs, rhs, dst, test = 0;
    switch (op) {
    case '/': case TOK_PDIV: case TOK_UDIV: case '%': case TOK_UMOD:
        symbian_divide(op);
        return;
    case TOK_SHL: case TOK_SHR: case TOK_SAR:
        symbian_shift(op);
        return;
    case '*':
        gv2(RC_INT, RC_INT);
        lhs = vtop[-1].r;
        rhs = vtop->r;
        dst = get_reg_ex(RC_INT, two2mask(lhs,rhs));
        o(0xe0000090 | (intr(dst)<<16) | (intr(lhs)<<8) | intr(rhs));
        vtop--;
        vtop->r = dst;
        return;
    case TOK_UMULL: {
        int high, low;
        gv2(RC_INT, RC_INT);
        lhs=vtop[-1].r; rhs=vtop->r;
        high=get_reg(RC_INT);
        vtop[-1].r2=high;
        low=get_reg_ex(RC_INT,regmask(lhs));
        o(0xe0800090 | (intr(high)<<16) | (intr(low)<<12) | (intr(lhs)<<8) | intr(rhs));
        vtop--;
        vtop->r=low;
        return;
    }
    case '+': opcode=8; break;
    case '-': opcode=4; break;
    case TOK_ADDC1: opcode=9; break;
    case TOK_SUBC1: opcode=5; break;
    case TOK_ADDC2: opcode=10; break;
    case TOK_SUBC2: opcode=12; break;
    case '&': opcode=0; break;
    case '|': opcode=24; break;
    case '^': opcode=2; break;
    default:
        if (op < TOK_ULT || op > TOK_GT) tcc_error("unsupported ARM integer operator %d", op);
        opcode=21; test=1;
    }
    vswap();
    lhs=gv(RC_INT);
    vswap();
    insn=0xe0000000 | (opcode<<20) | (intr(lhs)<<16);
    encoded=0;
    if ((vtop->r & (VT_VALMASK | VT_LVAL | VT_SYM)) == VT_CONST)
        encoded=stuff_const(insn | 0x02000000, vtop->c.i);
    if (encoded) {
        dst=test ? 0 : get_reg_ex(RC_INT,regmask(lhs));
    } else {
        rhs=gv(RC_INT);
        vswap(); lhs=gv(RC_INT); vswap();
        dst=test ? 0 : get_reg_ex(RC_INT,two2mask(lhs,rhs));
        encoded=0xe0000000 | (opcode<<20) | (intr(lhs)<<16) | intr(rhs);
    }
    o(encoded | (test ? 0 : intr(dst)<<12));
    vtop--;
    if (test) vset_VT_CMP(op);
    else vtop->r=dst;
}
