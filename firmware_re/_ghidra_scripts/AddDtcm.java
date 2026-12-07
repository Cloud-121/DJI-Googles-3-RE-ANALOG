// Pre-analysis: add DTCM + SHARERAM blocks so pointer refs resolve.
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.mem.Memory;
import ghidra.program.model.mem.MemoryBlock;

public class AddDtcm extends GhidraScript {
    void addblk(String name, long start, long size) {
        try {
            Address a = currentProgram.getAddressFactory().getDefaultAddressSpace().getAddress(start);
            MemoryBlock b = currentProgram.getMemory().createUninitializedBlock(name, a, size, false);
            b.setRead(true); b.setWrite(true); b.setExecute(false);
            println("added " + name + " @ " + Long.toHexString(start) + " size " + Long.toHexString(size));
        } catch (Exception e) {
            println("skip " + name + ": " + e);
        }
    }
    @Override
    public void run() throws Exception {
        addblk("DTCM", 0x20000000L, 0x90000L);
        addblk("SHARERAM", 0x73000000L, 0x100000L);
    }
}
