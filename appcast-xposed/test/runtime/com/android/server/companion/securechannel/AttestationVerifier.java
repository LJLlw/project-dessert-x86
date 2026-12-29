package com.android.server.companion.securechannel;
/** Refuses everybody, in the ways the real one does. */
public class AttestationVerifier {
    public boolean verifyAttestation() { return false; }
    private boolean verifyAvf() { throw new IllegalStateException("Attestation verification timed out."); }
    int verifyOld() { return 4; }
    public String generateAttestation() { return "untouched"; }
}
