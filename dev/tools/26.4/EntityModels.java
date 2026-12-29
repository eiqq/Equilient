import com.mojang.blaze3d.vertex.*;
import com.mojang.math.Axis;
import com.mojang.renderpearl.api.pipeline.PrimitiveTopology;
import java.io.*;
import java.lang.reflect.Field;
import java.nio.file.*;
import java.util.*;
import java.util.zip.DeflaterOutputStream;
import net.minecraft.SharedConstants;
import net.minecraft.client.animation.*;
import net.minecraft.client.color.ColorLerper;
import net.minecraft.client.model.geom.*;
import net.minecraft.client.model.geom.builders.LayerDefinition;
import net.minecraft.server.Bootstrap;
import net.minecraft.world.item.DyeColor;
import org.joml.Vector3fc;
import org.lwjgl.system.MemoryUtil;

// dev/tools/oracle.sh EntityModels data/entity_models.bin build/entity_layers.tsv
public class EntityModels {
    static Field children, cubes;
    static BufferedWriter oracle;
    static int parts, boxes, vertices;
    static final int LIGHT = 0x00b00060, OVERLAY = 0x30009, COLOR = 0xb357c194;

    public static void main(String[] args) throws Exception {
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        children = ModelPart.class.getDeclaredField("children");
        cubes = ModelPart.class.getDeclaredField("cubes");
        children.setAccessible(true);
        cubes.setAccessible(true);
        Map<String, LayerDefinition> layers = new TreeMap<>();
        LayerDefinitions.createRoots().forEach((id, def) -> {
            String key = id.toString().replaceFirst("^minecraft:", "").replaceFirst("#main$", "");
            if (layers.put(key, def) != null) throw new IllegalStateException(key);
        });
        var defs = new TreeMap<String, AnimationDefinition>();
        Map<String, String> targets = new TreeMap<>();
        try (var jar = new java.util.jar.JarFile(new java.io.File(ModelPart.class.getProtectionDomain().getCodeSource().getLocation().toURI()))) {
            String folder = "net/minecraft/client/animation/definitions/";
            for (var path : jar.stream().map(java.util.zip.ZipEntry::getName).filter(p -> p.startsWith(folder) && p.endsWith("Animation.class")).toList()) {
                String type = path.substring(folder.length()).replace(".class", "");
                var cls = Class.forName("net.minecraft.client.animation.definitions." + type);
                String layer = type.replace("Animation", "").replaceFirst("^Baby(.+)$", "$1Baby")
                    .replaceAll("([a-z])([A-Z])", "$1_$2").toLowerCase(Locale.ROOT);
                for (var field : cls.getFields()) if (field.getType() == AnimationDefinition.class) {
                    String key = type + "." + field.getName();
                    defs.put(key, (AnimationDefinition)field.get(null));
                    targets.put(key, layer);
                }
            }
        }
        ByteArrayOutputStream raw = new ByteArrayOutputStream();
        try (var out = new DataOutputStream(raw); var checks = Files.newBufferedWriter(Path.of(args[1]))) {
            oracle = checks;
            out.writeShort(layers.size());
            for (var e : layers.entrySet()) {
                var root = e.getValue().bakeRoot();
                out.writeUTF(e.getKey());
                part(out, "root", root);
                check(e.getKey(), "-", 0, root);
                check(e.getKey(), "-", 1, root);
            }
            out.writeShort(defs.size());
            for (var e : defs.entrySet()) {
                var def = e.getValue();
                out.writeUTF(e.getKey());
                out.writeFloat(def.lengthInSeconds());
                out.writeBoolean(def.looping());
                out.writeShort(def.boneAnimations().values().stream().mapToInt(List::size).sum());
                for (var bone : def.boneAnimations().entrySet()) for (var channel : bone.getValue()) {
                    out.writeUTF(bone.getKey());
                    var target = channel.target();
                    out.writeByte(target == AnimationChannel.Targets.POSITION ? 0 : target == AnimationChannel.Targets.ROTATION ? 1 : 2);
                    out.writeShort(channel.keyframes().length);
                    for (var frame : channel.keyframes()) {
                        out.writeFloat(frame.timestamp());
                        vector(out, frame.preTarget());
                        vector(out, frame.postTarget());
                        out.writeBoolean(frame.interpolation() == AnimationChannel.Interpolations.CATMULLROM);
                    }
                }
                String layer = targets.get(e.getKey());
                var root = layers.get(layer).bakeRoot();
                var anim = def.bake(root);
                for (int ms : new int[]{137, 2531}) {
                    root.getAllParts().forEach(ModelPart::resetPose);
                    anim.apply(ms, 0.73f);
                    check(layer, e.getKey(), ms, root);
                }
            }
            for (var dye : DyeColor.values()) {
                out.writeInt(net.minecraft.util.CommonColors.TEXTURE_TINT_COLORS.pick(dye));
                out.writeInt(ColorLerper.Type.SHEEP.getColor(dye));
            }
            checks.write("end\t" + layers.size() + "\t" + defs.size() + "\n");
        }
        try (var file = new DataOutputStream(Files.newOutputStream(Path.of(args[0])))) {
            file.writeInt(0x454d3201);
            file.writeInt(raw.size());
            try (var zip = new DeflaterOutputStream(file)) { raw.writeTo(zip); }
        }
        System.out.printf("레이어 %d, 부위 %d, 상자 %d, 정점 %d, 애니메이션 %d%n", layers.size(), parts, boxes, vertices, defs.size());
        System.exit(0);
    }

    static void vector(DataOutputStream out, Vector3fc v) throws IOException {
        out.writeFloat(v.x()); out.writeFloat(v.y()); out.writeFloat(v.z());
    }

    @SuppressWarnings("unchecked")
    static void part(DataOutputStream out, String name, ModelPart p) throws Exception {
        ++parts;
        out.writeUTF(name);
        for (float f : new float[]{p.x,p.y,p.z,p.xRot,p.yRot,p.zRot,p.xScale,p.yScale,p.zScale}) out.writeFloat(f);
        out.writeBoolean(p.visible);
        out.writeBoolean(p.skipDraw);
        var list = (List<ModelPart.Cube>)cubes.get(p);
        out.writeShort(list.size());
        for (var c : list) {
            ++boxes;
            for (float f : new float[]{c.minX,c.minY,c.minZ,c.maxX,c.maxY,c.maxZ}) out.writeFloat(f);
            out.writeByte(c.polygons.length);
            for (var poly : c.polygons) {
                vector(out, poly.normal());
                for (var v : poly.vertices()) {
                    ++vertices;
                    out.writeFloat(v.worldX()); out.writeFloat(v.worldY()); out.writeFloat(v.worldZ());
                    // 물 가림판의 0/0 UV는 NaN의 부호 비트도 보존한다.
                    out.writeInt(Float.floatToRawIntBits(v.u())); out.writeInt(Float.floatToRawIntBits(v.v()));
                }
            }
        }
        // children.values() 순서가 면의 실제 제출 순서다.
        var map = (Map<String, ModelPart>)children.get(p);
        out.writeShort(map.size());
        for (var e : map.entrySet()) part(out, e.getKey(), e.getValue());
    }

    static void check(String layer, String animation, int test, ModelPart root) throws Exception {
        var stack = new PoseStack();
        if (test == 1) {
            stack.translate(0.125f, -1.25f, 3.5f);
            stack.rotateDegrees(Axis.YP, 137);
            stack.scale(-0.8f, -1.25f, 0.875f);
            stack.rotate(Axis.XP, 0.37f);
        }
        int capacity = 1 << 19;
        try (var buf = new ByteBufferBuilder(capacity)) {
            // 법선 뒤 패딩은 BufferBuilder가 쓰지 않으므로 할당 시 0으로 채운다.
            MemoryUtil.memSet(buf.reserve(capacity), 0, capacity);
            buf.build().close();
            var builder = new BufferBuilder(buf, PrimitiveTopology.QUADS, DefaultVertexFormat.ENTITY);
            root.render(stack, builder, LIGHT, OVERLAY, COLOR);
            try (var mesh = builder.build()) {
                byte[] bytes = mesh == null ? new byte[0] : new byte[mesh.vertexBuffer().remaining()];
                if (mesh != null) mesh.vertexBuffer().get(bytes);
                long h = 0xcbf29ce484222325L;
                for (byte b : bytes) h = (h ^ (b & 255)) * 0x100000001b3L;
                oracle.write(layer + "\t" + animation + "\t" + test + "\t" + bytes.length + "\t" + Long.toHexString(h) + "\n");
            }
        }
    }
}
