import java.nio.file.Files;
import java.nio.file.Path;
import net.minecraft.SharedConstants;
import net.minecraft.core.registries.BuiltInRegistries;
import net.minecraft.server.Bootstrap;
import net.minecraft.world.entity.ai.attributes.RangedAttribute;

// 레지스트리 번호마다 최종 속성값에 적용할 범위
class BodyAttributes {
    public static void main(String[] args) throws Exception {
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        var registry = BuiltInRegistries.ATTRIBUTE;
        var table = new StringBuilder("#pragma once\n// dev/tools/oracle/BodyAttributes.java\nnamespace mc {\ninline constexpr double attributeRanges[][2] = {\n");
        for (int i = 0; i < registry.size(); ++i) {
            var a = (RangedAttribute) registry.byId(i);
            table.append("    {").append(a.getMinValue()).append(", ").append(a.getMaxValue())
                 .append("},  // ").append(registry.getKey(a)).append('\n');
        }
        Files.writeString(Path.of(args[0]), table.append("};\n}\n"));
    }
}
