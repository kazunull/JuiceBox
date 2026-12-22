/* Nur zum Binden: die Konsole laedt die echte libSceCustomMusicCore (Modul 0xE6).
 * Der OpenOrbis-Linker/FSELF berechnet die NIDs aus den Namen (Default-Suffix), die
 * gegen die echte Bibliothek aufloest. Identisch zum bgtest-Ansatz. */
#define STUB(name) int name(void) { return 0; }
STUB(sceCustomMusicCoreBgmClose)
STUB(sceCustomMusicCoreBgmOpen)
STUB(sceCustomMusicCoreBgmOutput)
STUB(sceCustomMusicCoreBgmStart)
STUB(sceCustomMusicCoreBgmStop)
STUB(sceCustomMusicCoreGetBgmAuthorityStatus)
STUB(sceCustomMusicCoreImposeSetPlayStatusInfo2)
STUB(sceCustomMusicCoreRegisterAppExFunctionTable)
STUB(sceCustomMusicCoreStartOperation2)
STUB(sceCustomMusicCoreStopOperation)
STUB(__PS4_NID_4VoG2aG23vk)
