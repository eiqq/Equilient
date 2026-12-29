// MCV=26.4 dev/tools/oracle.sh DrawDecisions [--generate]
import java.nio.file.Files;
import java.nio.file.Path;
import net.minecraft.SharedConstants;
import net.minecraft.client.renderer.gizmos.DrawableGizmoPrimitives;
import net.minecraft.gizmos.CuboidGizmo;
import net.minecraft.gizmos.GizmoStyle;
import net.minecraft.network.chat.Component;
import net.minecraft.network.chat.Style;
import net.minecraft.network.chat.numbers.*;
import net.minecraft.server.Bootstrap;
import net.minecraft.util.ARGB;
import net.minecraft.world.phys.AABB;
import net.minecraft.world.phys.Vec3;
import net.minecraft.world.scores.Score;

public class DrawDecisions {
    static int corner(Vec3 v) {
        return (int)v.x + 2*(int)v.y + 4*(int)v.z;
    }
    static DrawableGizmoPrimitives.Group box(int color) throws Exception {
        var g = new DrawableGizmoPrimitives();
        new CuboidGizmo(new AABB(0,0,0,1,1,1), GizmoStyle.strokeAndFill(color, 2.5f, color), true).emit(g,1);
        var field = DrawableGizmoPrimitives.class.getDeclaredField("opaque");
        field.setAccessible(true);
        return (DrawableGizmoPrimitives.Group)field.get(g);
    }
    public static void main(String[] args) throws Exception {
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        var s = new StringBuilder("// dev/tools/oracle.sh DrawDecisions --generate\n#pragma once\n\nnamespace mc::draw_data {\n");
        var white = box(-1);
        s.append("constexpr int faces[6][4] = {");
        for (var q : white.quads()) s.append("{%d,%d,%d,%d},".formatted(corner(q.a()),corner(q.b()),corner(q.c()),corner(q.d())));
        s.append("};\nconstexpr unsigned tint[3] = {");
        for (var line : white.lines()) if (corner(line.start()) == 0)
            s.append("0x%08xu,".formatted(ARGB.toABGR(line.color())));
        s.append("};\nconstexpr unsigned edgeColor[12] = {");
        for (var line : box(0xffe5e5e5).lines()) s.append("0x%08xu,".formatted(ARGB.toABGR(line.color())));
        s.append("};\nstruct Number { const char* text; int color; };\nconstexpr Number numbers[] = {");
        var score = new Score();
        score.value(-37);
        var styled = new StyledFormat(Style.EMPTY.withColor(0x123456));
        var fixed = new FixedFormat(Component.literal("fixed"));
        for (var fmt : new NumberFormat[]{null, styled, fixed, BlankFormat.INSTANCE}) {
            score.numberFormat(fmt);
            var result = score.formatValue(StyledFormat.NO_STYLE);
            var color = result.getStyle().getColor();
            s.append("{\"%s\",%d},".formatted(result.getString(), color == null ? -1 : color.getValue()));
        }
        s.append("};\n}  // namespace mc::draw_data\n");
        var path = Path.of("src/gen/26.4/draw_decisions.h");
        if (args.length == 1 && args[0].equals("--generate")) Files.writeString(path, s);
        else if (!Files.readString(path).equals(s.toString())) throw new AssertionError("도형과 점수 표 불일치");
    }
}
