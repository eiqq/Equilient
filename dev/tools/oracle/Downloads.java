// 서버 리소스팩을 받는 바닐라의 코드(HttpUtil.downloadFile)를 이상한 주소와 이상한 응답에 진짜로 돌려, 무엇을 묻고 무엇을 받는지 적는다
//   dev/tools/oracle.sh Downloads build/http/cases.tsv        src/app/verify_http.cpp 가 같은 응답을 우리 코드에 준다
// 칸: 이름, 주소, 바닐라가 받아 주는 주소인가, 크기 상한, 응답들(16진수, | 로 나눔), 결과(ok:내용의 16진수 | fail), 요청들(16진수, | 로 나눔). {} 는 서버의 자리
import com.google.common.hash.Hashing;
import java.io.*;
import java.net.*;
import java.nio.file.*;
import java.util.*;
import net.minecraft.util.HttpUtil;
import static java.nio.charset.StandardCharsets.*;

public class Downloads {
    record Case(String name, String url, int max, List<String> answers) {}
    static final List<Case> CASES = new ArrayList<>();
    static final List<byte[]> asked = Collections.synchronizedList(new ArrayList<>());
    static volatile List<String> answers;
    static String at;

    static String ok(String body) { return "HTTP/1.1 200 OK\r\nContent-Length: " + body.length() + "\r\n\r\n" + body; }
    static String reply(String head, String body) { return head.replace("\n", "\r\n") + "\r\n\r\n" + body; }
    static String moved(int code, String to) { return reply("HTTP/1.1 " + code + " Moved\nLocation: " + to + "\nSet-Cookie: a=b; Path=/\nContent-Length: 4", "move"); }
    static void url(String url) { CASES.add(new Case("주소 " + url, url, 1 << 20, List.of(ok("pack")))); }
    static void answer(String name, String... all) { CASES.add(new Case("응답 " + name, "http://{}/a/start.zip?v=1", 1 << 20, List.of(all))); }

    static void cases() {
        for (String s : new String[]{"http://{}/pack.zip", "http://{}/pack.zip#abc", "http://{}/pack.zip?x=1#abc", "http://{}/pack.zip?x=1#a#b", "http://{}/pack.zip#a?b=1", "http://{}", "http://{}?x=1", "http://{}#x", "http://{}/#x", "http://{}/?", "http://{}/pack.zip?",
            "HTTP://{}/pack.zip", "  http://{}/pack.zip \n", "url:http://{}/pack.zip", "http://{}/a b.zip", "http://{}/a+b.zip?c=d+e", "http://{}/팩.zip", "http://{}/팩.zip?이름=값", "http://{}/a%20b%ED%8C%A9.zip?x=%23%2f", "http://{}/pack%zz%.zip",
            "http://{}/a/../b/./c.zip", "http://{}/../x.zip", "http://{}/a/b/..", "http://{}/a/.", "http://{}/a/..%2fb.zip", "http://{}//two//slashes.zip", "http://{}/a|b^c`d{e}f\"g<h>.zip?q=[1]{2}|3", "http://user:pw@{}/pack.zip", "http://{}/pack.zip?url=http://x/y",
            "http://{}/pack.zip?a=1&b=2;c=3+4%2B", "http://{}/back\\slash.zip", "http://{}/pack.zip?q=\"x\"'y'", "http://{}/pack.zip?a=~!@$*()_-=,.:/?", "http://{}/a\tb.zip", "http://{}/a\nb.zip", "http:/{}/x", "http:x", "http://", "https://", "x", "", "file:///a.zip", "ftp://{}/a.zip",
            "jar:http://{}/a.zip!/", "//{}/x.zip", "http://{}/" + "long/".repeat(700) + "x.zip"}) url(s);
        for (int code : new int[]{300, 301, 302, 303, 304, 305, 306, 307, 308}) { answer(code + " 넘김", moved(code, "http://{}/b/end.zip"), ok("pack")); answer(code + " 갈 곳 없음", reply("HTTP/1.1 " + code + " x\nContent-Length: " + (code == 304 ? 0 : 4), code == 304 ? "" : "body")); }
        for (String to : new String[]{"http://{}/b/end.zip?dl=1#", "http://{}/b/end.zip#x", "/b/end.zip", "/b/end.zip?x=1#y", "end.zip", "../end.zip", "../../../end.zip", "./b/./end.zip", "?v=2", "#x", "", "//{}/b/end.zip", "HTTP://{}/b/end.zip", "  /b/end.zip  ", "http://{}", "http://{}?x", "/a b.zip",
            "/a%20b.zip?u=http%3A%2F%2Fx%2F", "/x?u=http://a/b", "/a|b\"c.zip", "/" + new String("팩".getBytes(UTF_8), ISO_8859_1) + ".zip", "/" + "long/".repeat(1400) + "x.zip"}) answer("넘김 " + (to.length() > 99 ? "긴 주소" : to), moved(302, to), ok("pack"));
        for (int hops : new int[]{3, 19, 20, 21}) { List<String> all = new ArrayList<>(); for (int i = 0; i < hops; i++) all.add(moved(302, "/hop" + i + "#")); all.add(ok("pack")); answer(hops + "번 넘김", all.toArray(String[]::new)); }
        answer("Location 둘", reply("HTTP/1.1 302 x\nLocation: /first\nLocation: /second\nContent-Length: 0", ""), ok("pack"));
        answer("소문자 머리말", reply("HTTP/1.1 302 x\nlocation:/end.zip\ncontent-length:0", ""), ok("pack"));
        for (int code : new int[]{201, 202, 203, 206, 226, 299, 400, 401, 403, 404, 407, 410, 416, 429, 451, 500, 502, 503, 599}) answer("상태 " + code, reply("HTTP/1.1 " + code + " x\nContent-Length: 4", "pack"));
        answer("상태 204", reply("HTTP/1.1 204 No Content", "")); answer("401 Basic", reply("HTTP/1.1 401 x\nWWW-Authenticate: Basic realm=\"x\"\nContent-Length: 4", "pack")); answer("401 NTLM", reply("HTTP/1.1 401 x\nWWW-Authenticate: NTLM\nContent-Length: 4", "pack"));
        answer("길이 없이 끊음", reply("HTTP/1.1 200 OK", "pack until close")); answer("HTTP/1.0", reply("HTTP/1.0 200 OK", "pack")); answer("까닭 없는 상태 줄", reply("HTTP/1.1 200\nContent-Length: 4", "pack")); answer("LF 뿐인 줄", "HTTP/1.1 200 OK\nContent-Length: 4\n\npack");
        answer("덩이", reply("HTTP/1.1 200 OK\nTransfer-Encoding: chunked", "4\r\npack\r\n3\r\nend\r\n0\r\n\r\n")); answer("덩이에 덧붙인 것", reply("HTTP/1.1 200 OK\nTransfer-Encoding: Chunked", "4;x=y\r\npack\r\n00A\r\n0123456789\r\n0\r\nTail: x\r\n\r\n"));
        answer("덩이와 길이", reply("HTTP/1.1 200 OK\nContent-Length: 99\nTransfer-Encoding: chunked", "4\r\npack\r\n0\r\n\r\n")); answer("덩이가 도중에 끊김", reply("HTTP/1.1 200 OK\nTransfer-Encoding: chunked", "4\r\npack\r\n8\r\nen"));
        answer("길이보다 짧음", reply("HTTP/1.1 200 OK\nContent-Length: 10", "pack")); answer("길이보다 김", reply("HTTP/1.1 200 OK\nContent-Length: 4", "packmore")); answer("길이 0", reply("HTTP/1.1 200 OK\nContent-Length: 0", "")); answer("길이가 글자", reply("HTTP/1.1 200 OK\nContent-Length: x", "pack"));
        answer("길이 음수", reply("HTTP/1.1 200 OK\nContent-Length: -1", "pack")); answer("길이 둘", reply("HTTP/1.1 200 OK\nContent-Length: 4\nContent-Length: 4", "pack")); answer("콜론 앞의 빈칸", reply("HTTP/1.1 200 OK\nContent-Length : 4", "pack")); answer("콜론 없는 줄", reply("HTTP/1.1 200 OK\nnonsense\nContent-Length: 4", "pack"));
        answer("접힌 줄", reply("HTTP/1.1 200 OK\nX-A: 1\n  2\nContent-Length: 4", "pack")); answer("한글 머리말", new String(reply("HTTP/1.1 200 OK\nContent-Disposition: attachment; filename=\"팩.zip\"\nContent-Length: 4", "pack").getBytes(UTF_8), ISO_8859_1));
        answer("gzip 이라 적힌 것", reply("HTTP/1.1 200 OK\nContent-Encoding: gzip\nContent-Length: 4", "pack")); answer("진짜 gzip", reply("HTTP/1.1 200 OK\nContent-Encoding: gzip\nContent-Length: 24", new String(HexFormat.of().parseHex("1f8b08000000000000032b484cce0600ae4bd5a704000000"), ISO_8859_1)));
        answer("100 다음에 200", "HTTP/1.1 100 Continue\r\n\r\n" + ok("pack")); answer("103 다음에 200", "HTTP/1.1 103 Early Hints\r\nLink: </x>\r\n\r\n" + ok("pack")); answer("HTTP 가 아닌 것", "hello there\r\n\r\npack"); answer("빈 답", "");
        answer("글로 된 것", reply("HTTP/1.1 200 OK\nContent-Type: text/html; charset=euc-kr\nContent-Length: 4", "pack")); answer("쿠키", reply("HTTP/1.1 302 x\nSet-Cookie: k=v\nLocation: /c\nContent-Length: 0", ""), ok("pack")); answer("긴 머리말", reply("HTTP/1.1 200 OK\nX-Long: " + "y".repeat(20000) + "\nContent-Length: 4", "pack"));
        CASES.add(new Case("상한과 같음", "http://{}/x", 4, List.of(ok("pack")))); CASES.add(new Case("상한을 넘음", "http://{}/x", 3, List.of(ok("pack")))); CASES.add(new Case("길이 없이 상한을 넘음", "http://{}/x", 3, List.of(reply("HTTP/1.1 200 OK", "pack"))));
    }

    static void serve(Socket s) {
        try (s) {
            s.setSoTimeout(3000);
            InputStream in = s.getInputStream();
            ByteArrayOutputStream head = new ByteArrayOutputStream();
            for (int end = 0, b; end < 4 && (b = in.read()) >= 0; ) { head.write(b); end = b == (end % 2 == 0 ? '\r' : '\n') ? end + 1 : b == '\r' ? 1 : 0; }
            if (head.size() == 0) return;
            int n; synchronized (asked) { n = asked.size(); asked.add(head.toByteArray()); }
            s.getOutputStream().write(answers.get(Math.min(n, answers.size() - 1)).replace("{}", at).getBytes(ISO_8859_1));
            s.getOutputStream().flush(); s.shutdownOutput(); while (in.read() >= 0) {}
        } catch (IOException e) {}
    }

    public static void main(String[] args) throws Exception {
        ServerSocket server = new ServerSocket(0, 50, InetAddress.getByName("127.0.0.1")); at = "127.0.0.1:" + server.getLocalPort();
        Thread.ofPlatform().daemon().start(() -> { while (true) try { Socket s = server.accept(); Thread.ofPlatform().daemon().start(() -> serve(s)); } catch (IOException e) { return; } });
        cases();
        Path to = Path.of(args[0]), dir = Files.createDirectories(to.toAbsolutePath().getParent().resolve("got"));
        Map<String, String> headers = new LinkedHashMap<>(); for (String h : List.of("X-Minecraft-Username", "X-Minecraft-UUID", "X-Minecraft-Version", "X-Minecraft-Version-ID", "X-Minecraft-Pack-Format")) headers.put(h, "x"); headers.put("User-Agent", "Minecraft Java/x");
        StringBuilder out = new StringBuilder(); HexFormat hex = HexFormat.of(); int good = 0;
        for (Case c : CASES) {
            asked.clear(); answers = c.answers;
            URL url = null; String result = "fail";
            try { url = new URL(c.url.replace("{}", at)); if (!url.getProtocol().equals("http") && !url.getProtocol().equals("https")) url = null; } catch (MalformedURLException e) {}  // ClientCommonPacketListenerImpl.parseResourcePackUrl
            if (url != null) try {
                Path f = HttpUtil.downloadFile(dir, url, headers, Hashing.sha1(), null, c.max, Proxy.NO_PROXY, new HttpUtil.DownloadProgressListener() { public void requestStart() {} public void downloadStart(OptionalLong n) {} public void downloadedBytes(long n) {} public void requestFinished(boolean b) {} });
                result = "ok:" + hex.formatHex(Files.readAllBytes(f)); good++;
            } catch (Throwable e) { System.out.println(c.name + " -> " + (e.getCause() != null ? e.getCause() : e)); }
            List<String> sent = new ArrayList<>(); for (String a : c.answers) sent.add(hex.formatHex(a.getBytes(ISO_8859_1)));
            List<String> heads = new ArrayList<>(); synchronized (asked) { for (byte[] a : asked) heads.add(hex.formatHex(new String(a, ISO_8859_1).replace(at, "{}").getBytes(ISO_8859_1))); }
            out.append(String.join("\t", hex.formatHex(c.name.getBytes(UTF_8)), hex.formatHex(c.url.getBytes(UTF_8)), url != null ? "1" : "0", "" + c.max, String.join("|", sent), result, String.join("|", heads))).append('\n');
        }
        Files.writeString(to, out.toString()); System.out.println("경우 " + CASES.size() + "개, 바닐라가 받은 것 " + good + "개"); System.exit(0);
    }
}
