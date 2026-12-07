// Find writers of L1C scan slots / RF ctx and decompile the RF-apply path.
import ghidra.app.script.GhidraScript;
import ghidra.app.decompiler.*;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import ghidra.program.model.scalar.Scalar;
import ghidra.program.model.lang.Register;
import ghidra.util.task.ConsoleTaskMonitor;
import java.io.*;
import java.util.*;

public class ScanXref extends GhidraScript {
    static final String OUT = "/tmp/opencode/ghidra_out";
    long[][] windows = {
        {0x20086a00L, 0x20086c00L}, // SCAN_SLOTS
        {0x20048e00L, 0x20049100L}, // RF_CTX
        {0x20086000L, 0x20086100L}, // PHY_BASE
        {0x20052a00L, 0x20053000L}, // N3_CTX
    };
    String[] wnames = {"SCAN_SLOTS","RF_CTX","PHY_BASE","N3_CTX"};

    Address A(long x){ return currentProgram.getAddressFactory().getDefaultAddressSpace().getAddress(x); }

    @Override
    public void run() throws Exception {
        new File(OUT).mkdirs();
        FunctionManager fm = currentProgram.getFunctionManager();
        Listing listing = currentProgram.getListing();
        ReferenceManager rm = currentProgram.getReferenceManager();

        // 1. references into DTCM windows
        PrintWriter hits = new PrintWriter(new FileWriter(OUT+"/dtcm_refs.txt"));
        int cnt=0;
        AddressIterator ait = rm.getReferenceSourceIterator(currentProgram.getMinAddress(), true);
        while (ait.hasNext()) {
            Address from = ait.next();
            for (Reference r : rm.getReferencesFrom(from)) {
                Address to = r.getToAddress();
                if (to==null) continue;
                long off = to.getOffset();
                for (int i=0;i<windows.length;i++){
                    if (off>=windows[i][0] && off<windows[i][1]){
                        Function fn = fm.getFunctionContaining(from);
                        String fnn = fn!=null ? fn.getName()+"@"+fn.getEntryPoint() : "?";
                        hits.printf("%s to=%08x from=%s type=%s in=%s%n", wnames[i], off, from, r.getReferenceType(), fnn);
                        cnt++;
                    }
                }
            }
        }
        hits.printf("TOTAL %d%n", cnt);
        hits.close();
        println("dtcm_refs hits: "+cnt);

        // 2. scalar operand scan
        PrintWriter sc = new PrintWriter(new FileWriter(OUT+"/scalar_scan.txt"));
        int scnt=0;
        InstructionIterator ii = listing.getInstructions(true);
        while (ii.hasNext()){
            Instruction ins = ii.next();
            for (int oi=0; oi<ins.getNumOperands(); oi++){
                for (Object o : ins.getOpObjects(oi)){
                    if (o instanceof Scalar){
                        long v = ((Scalar)o).getUnsignedValue();
                        for (int i=0;i<windows.length;i++){
                            if (v>=windows[i][0] && v<windows[i][1]){
                                sc.printf("%s val=%08x at=%s : %s%n", wnames[i], v, ins.getAddress(), ins);
                                scnt++;
                            }
                        }
                    }
                }
            }
        }
        sc.printf("TOTAL %d%n", scnt);
        sc.close();
        println("scalar hits: "+scnt);

        // 3. decompile key functions
        DecompInterface di = new DecompInterface();
        di.openProgram(currentProgram);
        ConsoleTaskMonitor mon = new ConsoleTaskMonitor();
        long[][] targets = {
            {0x71043dd8L,0}, {0x71043a34L,1}, {0x7104382cL,2}, {0x71043e4cL,3},
            {0x7100c060L,4}, {0x710123d0L,5}, {0x7102fdb8L,6}, {0x7102d764L,7},
            {0x71018ce0L,8}, {0x710241baL,9}, {0x710439e4L,10}, {0x71043604L,11},
        };
        String[] tnames = {"l1c_urgent","l1c_period","l1c_measure","link_apply_C4C",
            "rf_prog_C060","rfic_builder","meas_FDB8","rec_accessor","rearm_mode6",
            "measrep_caller","l1c_para_calc","cp_2_l1c"};
        PrintWriter dec = new PrintWriter(new FileWriter(OUT+"/decomp.c"));
        for (long[] t : targets){
            long addr=t[0]; String nm=tnames[(int)t[1]];
            Function fn = fm.getFunctionContaining(A(addr));
            if (fn==null) fn = fm.getFunctionAt(A(addr & ~1L));
            dec.printf("%n%n/* ===== %s @ %08x ===== */%n", nm, addr);
            if (fn==null){ dec.println("// no function"); continue; }
            DecompileResults res = di.decompileFunction(fn, 90, mon);
            if (res!=null && res.getDecompiledFunction()!=null)
                dec.print(res.getDecompiledFunction().getC());
            else dec.println("// decompile failed");
        }
        dec.close();
        println("decomp written");
    }
}
