// Ludoris pre-analysis script. Keeps the analysis offline: remote symbol servers are never searched.
// Runs inside Ghidra's headless analyzer; it only changes analysis options of the temporary project.
import ghidra.app.script.GhidraScript;

public class LudorisPre extends GhidraScript {
    @Override
    protected void run() throws Exception {
        final String[][] options = {
            {"PDB Universal.Search remote symbol servers", "false"},
        };
        for (String[] o : options) {
            try {
                setAnalysisOption(currentProgram, o[0], o[1]);
                println("ludoris-pre: set '" + o[0] + "' = " + o[1]);
            } catch (Exception e) {
                println("ludoris-pre: option '" + o[0] + "' not available (" + e.getClass().getSimpleName() + ")");
            }
        }
    }
}
