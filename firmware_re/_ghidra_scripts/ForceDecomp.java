// Force Thumb disassembly across the image, create functions, decompile targets.
import ghidra.app.script.GhidraScript;
import ghidra.app.decompiler.*;
import ghidra.app.cmd.disassemble.ArmDisassembleCommand;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.lang.Register;
import ghidra.program.model.symbol.SourceType;
import ghidra.util.task.ConsoleTaskMonitor;
import java.io.*;

public class ForceDecomp extends GhidraScript {
    static final String OUT = "/tmp/opencode/ghidra_out";
    Address A(long x){ return currentProgram.getAddressFactory().getDefaultAddressSpace().getAddress(x); }

    @Override
    public void run() throws Exception {
        new File(OUT).mkdirs();
        ConsoleTaskMonitor mon = new ConsoleTaskMonitor();

        long[][] targets = {
            {0x71043dd8L,0}, {0x71043a34L,1}, {0x7104382cL,2}, {0x71043e4cL,3},
            {0x7100c060L,4}, {0x710123d0L,5}, {0x7102fdb8L,6}, {0x7102d764L,7},
            {0x71018ce0L,8}, {0x710241baL,9}, {0x710439e4L,10}, {0x710300d0L,11},
            {0x7102b14eL,12}, {0x71004dfeL,13}, {0x71036fd8L,14},
        };
        String[] tnames = {"l1c_urgent","l1c_period","l1c_measure","link_apply_C4C",
            "rf_prog_C060","rfic_builder","meas_FDB8","rec_accessor","rearm_mode6",
            "measrep_caller","l1c_para_calc","deferred_300d0","state_set_b14e",
            "call_4dfe","call_36fd8"};

        // Thumb-disassemble starting at each target (follows flow). TMode=1.
        Register tmode = currentProgram.getProgramContext().getRegister("TMode");
        for (long[] t : targets){
            Address a = A(t[0] & ~1L);
            try {
                if (tmode!=null) currentProgram.getProgramContext().setValue(tmode, a, a, java.math.BigInteger.ONE);
            } catch (Exception e){}
            ArmDisassembleCommand cmd = new ArmDisassembleCommand(a, null, true); // thumb=true
            cmd.applyTo(currentProgram, mon);
        }
        // Also blanket-disassemble the whole code area to resolve callees.
        Address start = A(0x71000000L);
        ArmDisassembleCommand all = new ArmDisassembleCommand(start, null, true);
        all.applyTo(currentProgram, mon);

        FunctionManager fm = currentProgram.getFunctionManager();
        for (long[] t : targets){
            Address a = A(t[0] & ~1L);
            if (fm.getFunctionAt(a)==null){
                try { createFunction(a, tnames[(int)t[1]]); } catch (Exception e){}
            }
        }

        DecompInterface di = new DecompInterface();
        di.openProgram(currentProgram);
        PrintWriter dec = new PrintWriter(new FileWriter(OUT+"/decomp2.c"));
        for (long[] t : targets){
            long addr=t[0]; String nm=tnames[(int)t[1]];
            Address a = A(addr & ~1L);
            Function fn = fm.getFunctionContaining(a);
            if (fn==null) fn = fm.getFunctionAt(a);
            dec.printf("%n%n/* ===== %s @ %08x ===== */%n", nm, addr);
            if (fn==null){ dec.println("// no function"); continue; }
            DecompileResults res = di.decompileFunction(fn, 120, mon);
            if (res!=null && res.getDecompiledFunction()!=null)
                dec.print(res.getDecompiledFunction().getC());
            else dec.println("// decompile failed: " + (res!=null?res.getErrorMessage():"null"));
        }
        dec.close();
        println("decomp2 written");
    }
}
