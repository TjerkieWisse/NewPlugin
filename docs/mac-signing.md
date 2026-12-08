# Signing the Mac installer

When the Mac installer is signed with your Developer ID and notarized by Apple, buyers can open it with a
double-click: no "unidentified developer" warning, and no trip to *Privacy & Security*. The build
(`.github/workflows/build.yml` and `installer/mac/build-pkg.sh`) signs and notarizes the installer by
itself once five secrets are in the repository. Without them it builds the installer unsigned, as before.

You do this once. It needs your Apple Developer account to be active, and a Mac. Xcode isn't needed.

## 1. Make the two certificates

Apple has two "Developer ID" certificates. **Developer ID Application** signs the plugins, the app and the
AI runtime. **Developer ID Installer** signs the `.pkg`. Only the account holder (you) can make them.

1. On your Mac, open **Keychain Access** (Applications → Utilities).
2. In the menu bar, choose **Keychain Access → Certificate Assistant → Request a Certificate From a
   Certificate Authority…**
3. Enter your email address and your name. Leave *CA Email Address* empty. Choose **Saved to disk**, then
   **Continue**, and save the `CertificateSigningRequest.certSigningRequest` file.
4. Go to <https://developer.apple.com/account/resources/certificates/list> and click the **+** button.
5. Under *Software*, choose **Developer ID Application**, then **Continue**. If you're asked for a
   profile type, keep **G2 Sub-CA**. Upload the file from step 3, **Continue**, then **Download**.
6. Make a second request file: steps 2 and 3 again, saved under another name (Apple takes each request
   file only once).
7. Back on the website: **+**, then **Developer ID Installer**, upload the new file, and download.
8. Double-click both downloaded `.cer` files. They go into Keychain Access.

## 2. Export them in one file

1. In Keychain Access, click **login** on the left, then the **My Certificates** tab.
2. You should see *Developer ID Application: Your Name (TEAMID)* and *Developer ID Installer: Your Name
   (TEAMID)*, each with a small arrow (the private key is inside). Click one, then Cmd-click the other,
   so both are selected.
3. Right-click → **Export 2 items…** Save as `kitnap-certificates.p12` and choose a password (a long,
   random one; you'll paste it into GitHub).
4. In Terminal, copy the file as text:

   ```
   base64 -i ~/Desktop/kitnap-certificates.p12 | pbcopy
   ```

   (Change the path to where you saved it.) The text is now on your clipboard for step 4.

Keep the `.p12` file and its password somewhere safe, like a password manager. Anyone with both can sign
software in your name. Don't put the file in the repository.

## 3. Make a notary key

Notarization means Apple scans the installer for malware. The build does this with an App Store Connect
API key.

1. Go to <https://appstoreconnect.apple.com/access/integrations/api> (*Users and Access → Integrations →
   App Store Connect API*). The first time, you may need to click **Request Access** and accept.
2. Under **Team Keys**, click **+** (or *Generate API Key*). Name it `KITNAP notarization`, choose the
   **Developer** access, and click **Generate**.
3. Click **Download** next to the new key. You get `AuthKey_XXXXXXXXXX.p8`. **You can download it only
   once.**
4. Note the **Key ID** (in the key's row) and the **Issuer ID** (above the table).

## 4. Add the secrets to GitHub

On GitHub, open the repository, then **Settings → Secrets and variables → Actions → New repository
secret**. Add these five:

| Name | Value |
|---|---|
| `MAC_CERTIFICATES_P12` | the text from step 2.4 (paste it) |
| `MAC_CERTIFICATES_PASSWORD` | the password from step 2.3 |
| `MAC_NOTARY_KEY` | the whole `.p8` file: run `pbcopy < ~/Downloads/AuthKey_XXXXXXXXXX.p8` and paste |
| `MAC_NOTARY_KEY_ID` | the Key ID from step 3.4 |
| `MAC_NOTARY_ISSUER` | the Issuer ID from step 3.4 |

Secrets can't be read back, not even by you, and they never show in the build logs.

## 5. Check it

Run the build again: in the **Actions** tab, choose *Build → Run workflow*, or push a commit. In the
macOS job:

- **macOS signing certificates** shows `Signing with: Developer ID Application: … / Developer ID
  Installer: …`
- **macOS installer** ends with `Built build/installer/KITNAP-x.y.z-macOS.pkg (signed and notarized)`.
  Apple's check usually takes a few minutes.

Download the installer from the run's *Artifacts* and open it: it should open straight away. In
Terminal, `spctl --assess --type install -vv KITNAP-*.pkg` says `accepted` and `source=Notarized Developer
ID`.

Then upload that installer to the *KITNAP installers* File Downloads benefit on Polar, and disable the old
one.

## If something fails

- **"The .p12 must hold both…"**: the export in step 2 had only one certificate, or the certificate
  without its key. Select both entries under *My Certificates* (not under *Certificates*) and export
  again.
- **"Notarization failed: Invalid"**: Apple's log is printed just above, and says which file it didn't
  accept.
- **The certificate expires** after five years. Make a new one the same way and update the two
  certificate secrets. Installers signed before then keep working.
