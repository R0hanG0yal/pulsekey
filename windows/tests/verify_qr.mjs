import fs from 'node:fs';
import vm from 'node:vm';
import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import path from 'node:path';
import os from 'node:os';

const hpp = fs.readFileSync(new URL('../desktop-ui/dashboard_html.hpp', import.meta.url), 'utf8');
const start = hpp.indexOf('// ---- Self-contained QR Code Encoder');
const end = hpp.indexOf('</script>', start);
const qrJs = hpp.slice(start, end);

const ctx = { TextEncoder, Uint8Array, Int8Array, Array, Math, Error };
vm.createContext(ctx);
vm.runInContext(qrJs, ctx);

const payloads = [
  'pulsekey://pair?d=eyJ2IjoxLCJwY0lkIjoicGNfMTIzNDU2In0',
  'pulsekey://pair?d=' + 'A'.repeat(420),
];

const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'qr_check_'));
const javaFile = path.join(tmpDir, 'QrCheck.java');
fs.writeFileSync(javaFile, `
import com.google.zxing.*;
import com.google.zxing.common.BitMatrix;
import com.google.zxing.common.HybridBinarizer;
import com.google.zxing.qrcode.QRCodeReader;
import java.nio.file.*;
import java.util.*;

public class QrCheck {
  public static void main(String[] args) throws Exception {
    List<String> lines = Files.readAllLines(Path.of(args[0]));
    int n = lines.size();
    int quiet = 4;
    int total = n + quiet * 2;
    byte[] lum = new byte[total * total];
    Arrays.fill(lum, (byte) 255);
    for (int r = 0; r < n; r++) {
      String row = lines.get(r);
      for (int c = 0; c < n; c++) {
        if (row.charAt(c) == '1') {
          lum[(r + quiet) * total + (c + quiet)] = 0;
        }
      }
    }
    LuminanceSource src = new PlanarYUVLuminanceSource(lum, total, total, 0, 0, total, total, false);
    BinaryBitmap bmp = new BinaryBitmap(new HybridBinarizer(src));
    Result res = new QRCodeReader().decode(bmp);
    System.out.println(res.getText());
  }
}
`);

const zxingJar = path.join(
  os.homedir(),
  '.gradle', 'caches', 'modules-2', 'files-2.1', 'com.google.zxing', 'core', '3.4.1',
  '1869da97e9b2b60b5ff2fcaf55899174b93ae25d', 'core-3.4.1.jar'
);

execFileSync('javac', ['-cp', zxingJar, javaFile]);

try {
  for (let i = 0; i < payloads.length; i++) {
    const p = payloads[i];
    const mat = ctx.makeQrMatrix(p);
    const matFile = path.join(tmpDir, `mat_${i}.txt`);
    const lines = [];
    for (let r = 0; r < mat.length; r++) {
      let s = '';
      for (let c = 0; c < mat.length; c++) s += mat[r][c] ? '1' : '0';
      lines.push(s);
    }
    fs.writeFileSync(matFile, lines.join('\n'));
    const decoded = execFileSync('java', ['-cp', `${tmpDir};${zxingJar}`, 'QrCheck', matFile], { encoding: 'utf8' }).trim();
    assert.equal(decoded, p, `QR decode mismatch for payload ${i}`);
  }
  console.log('QR_ENCODER_ZXING_DECODE_PASSED');
} finally {
  fs.rmSync(tmpDir, { recursive: true, force: true });
}
