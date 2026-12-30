// dev/tools/oracle.sh Exchange build/exchange.tsv      (MCV=26.4 나 그 뒤)
// 26.4 부터의 열쇠 나누기를 진짜 클래스로 돌린 정답. 비밀 열쇠를 정해 두어 늘 같은 답이 나온다
import java.math.BigInteger;
import java.nio.file.*;
import java.security.*;
import java.security.spec.*;
import java.util.*;
import net.minecraft.util.crypto.*;

public class Exchange {
    static KeyPair pair(byte[] secret) throws Exception {  // 비밀 열쇠에서 공개 키까지: 기준점(u=9)과 곱한다
        var f = KeyFactory.getInstance("XDH"); var mine = f.generatePrivate(new XECPrivateKeySpec(NamedParameterSpec.X25519, secret));
        var a = javax.crypto.KeyAgreement.getInstance("XDH"); a.init(mine); a.doPhase(f.generatePublic(new XECPublicKeySpec(NamedParameterSpec.X25519, BigInteger.valueOf(9))), true);
        byte[] u = a.generateSecret(); for (int i = 0; i < 16; i++) { byte t = u[i]; u[i] = u[31 - i]; u[31 - i] = t; }
        return new KeyPair(f.generatePublic(new XECPublicKeySpec(NamedParameterSpec.X25519, new BigInteger(1, u))), mine);
    }
    static String hex(byte[] b) { return HexFormat.of().formatHex(b); }
    public static void main(String[] args) throws Exception {
        var random = new Random(26_4); var out = new ArrayList<String>(); String[] names = {"Steve", "Alex", "Builder_Three", "a", "ABCDEFGHIJ123456"}, servers = {"", "0123456789abcdef0123", "-1f"};
        for (int i = 0; i < 200; i++) {
            byte[] a = new byte[32], b = new byte[32]; random.nextBytes(a); random.nextBytes(b); long salt = random.nextLong(); boolean ask = random.nextBoolean(); int protocol = 778 + i % 2; String name = names[i % 5], server = servers[i % 3];
            var info = new SessionCommonInfo(protocol, salt, ask); KeyPair A = pair(a), B = pair(b);
            var mine = new SessionKeyExchange(info, SessionKeyExchange.DEFAULT_CLIENT_SIDE, name, B).createSessionKeys(new PublicPeerInfo(A.getPublic(), server)); var theirs = new SessionKeyExchange(info, SessionKeyExchange.DEFAULT_SERVER_SIDE, server, A).createSessionKeys(new PublicPeerInfo(B.getPublic(), name));
            if (!Arrays.equals(mine.computeIntegrityDigest(), theirs.computeIntegrityDigest())) throw new IllegalStateException();
            var side = SessionKeyExchange.DEFAULT_CLIENT_SIDE; var iv = new StreamCryptoUtils.IVGenerator(mine.computeIntegrityDigest()).generatePair();
            out.add(String.join("\t", hex(b), hex(A.getPublic().getEncoded()), server, name, "" + protocol, "" + salt, ask ? "1" : "0", hex(B.getPublic().getEncoded()), hex(mine.computeIntegrityDigest()), mine.computeKeysAuthenticationDigest(),
                hex(mine.inboundStreamKey(side).getEncoded()), hex(iv.serverToClient().getIV()), hex(mine.outboundStreamKey(side).getEncoded()), hex(iv.clientToServer().getIV())));
        }
        Files.write(Path.of(args[0]), out); System.out.println(out.size() + "개");
    }
}
