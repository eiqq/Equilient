import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import net.minecraft.SharedConstants;
import net.minecraft.network.ProtocolInfo;
import net.minecraft.network.protocol.configuration.ConfigurationProtocols;
import net.minecraft.network.protocol.game.GameProtocols;
import net.minecraft.network.protocol.handshake.HandshakeProtocols;
import net.minecraft.network.protocol.login.LoginProtocols;
import net.minecraft.server.Bootstrap;

/** 바닐라의 패킷 번호표를 C++ 헤더로 뽑는다. 사용: Packets src/gen/packet_ids.h */
public class Packets {
    public static void main(String[] args) throws Exception {
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        List<String> out = new ArrayList<>(List.of(
            "#pragma once",
            "// 만든 파일: dev/tools/oracle.sh Packets src/gen/packet_ids.h   손으로 고치지 않는다.",
            "#include <string_view>",
            "namespace mc::packets {",
            "constexpr int kProtocolVersion = " + SharedConstants.getProtocolVersion() + ";",
            "constexpr std::string_view kVersionName = \"" + SharedConstants.getCurrentVersion().id() + "\";"));
        for (ProtocolInfo.DetailsProvider p : List.of(HandshakeProtocols.SERVERBOUND_TEMPLATE, LoginProtocols.SERVERBOUND_TEMPLATE, LoginProtocols.CLIENTBOUND_TEMPLATE,
            ConfigurationProtocols.SERVERBOUND_TEMPLATE, ConfigurationProtocols.CLIENTBOUND_TEMPLATE, GameProtocols.SERVERBOUND_TEMPLATE, GameProtocols.CLIENTBOUND_TEMPLATE)) {
            ProtocolInfo.Details d = p.details();
            String ns = d.id().id() + "_" + (d.flow().id().startsWith("server") ? "out" : "in"); // 클라이언트 입장: out = 보냄, in = 받음
            List<String> names = new ArrayList<>();
            d.listPackets((type, id) -> {
                if (id != names.size()) throw new IllegalStateException("번호가 이어지지 않음: " + type);
                names.add(type.id().getPath());
            });
            out.add("namespace " + ns + " {");
            out.add("enum Id : int {");
            for (int i = 0; i < names.size(); i++) out.add("    " + names.get(i).toUpperCase(Locale.ROOT).replace('/', '_') + " = " + i + ",");
            out.add("};");
            out.add("constexpr std::string_view kNames[] = {" + String.join(", ", names.stream().map(n -> "\"" + n + "\"").toList()) + "};");
            out.add("}");
            System.out.println(ns + " " + names.size() + "개");
        }
        out.add("}  // namespace mc::packets");
        Files.createDirectories(Path.of(args[0]).getParent());
        Files.write(Path.of(args[0]), out);
        System.exit(0);
    }
}
