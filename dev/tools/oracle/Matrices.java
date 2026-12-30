// 카메라 행렬의 정답: 무작위 각도로 만든 회전·보기·투영과 자세 스택 연산의 비트를 적는다.
//   dev/tools/oracle.sh Matrices build/matrices.bin      이어서 build/main/verify_matrices.exe build/matrices.bin
import com.mojang.blaze3d.vertex.PoseStack;
import com.mojang.math.Axis;
import java.io.*;
import java.util.Random;
import org.joml.*;

public class Matrices {
    static DataOutputStream out;
    static void put(float... v) throws IOException { for (float f : v) out.writeInt(Float.floatToRawIntBits(f)); }
    static void put(Quaternionf q) throws IOException { put(q.x, q.y, q.z, q.w); }
    static void put(Matrix4f m) throws IOException { put(m.get(new float[16])); }

    public static void main(String[] a) throws IOException {
        out = new DataOutputStream(new BufferedOutputStream(new FileOutputStream(a[0])));
        Random r = new Random(7);
        int n = 20000;
        out.writeInt(n);
        for (int i = 0; i < n; i++) {
            float yaw = i % 8 == 0 ? (i / 8 % 16) * 22.5F - 180 : r.nextFloat() * 1440 - 720, pitch = i % 8 == 1 ? (i / 8 % 5) * 45 - 90 : r.nextFloat() * 180 - 90;
            float fov = 30 + r.nextFloat() * 90, w = 320 + r.nextInt(3000), h = 240 + r.nextInt(2000), far = 128 + r.nextInt(8000);
            float x = r.nextFloat() * 60 - 30, y = r.nextFloat() * 60 - 30, z = r.nextFloat() * 60 - 30, s = r.nextFloat() * 3 + 0.01F, t = r.nextFloat();
            put(yaw, pitch, fov, w, h, far, x, y, z, s, t);
            Quaternionf q = new Quaternionf().rotationYXZ((float)java.lang.Math.PI - yaw * (float)(java.lang.Math.PI / 180.0), -pitch * (float)(java.lang.Math.PI / 180.0), 0.0F);
            put(q);
            put(new Matrix4f().rotation(q.conjugate(new Quaternionf())));
            put(new Matrix4f().setPerspective(fov * (float)(java.lang.Math.PI / 180.0), w / h, far, 0.05F, true));
            put(new Matrix4f().setOrtho(0, w, h, 0, 11000, 1000, true));
            Quaternionf b = new Quaternionf().rotationYXZ(x, y, z);
            put(q.slerp(b, t, new Quaternionf()));
            Vector3f turned = q.transform(new Vector3f(x, y, z));
            put(turned.x, turned.y, turned.z);
            // 디스플레이 엔티티가 쓰는 순서: 옮기고, 돌리고, 변환을 곱하고, 뒤집고, 줄인다
            PoseStack p = new PoseStack();
            p.translate(x, y, z);
            p.rotate(q);
            p.mulPose(new Matrix4f().translation(z, x, y).rotate(b).scale(s, s * 2, s / 3).rotate(q));
            p.rotate(Axis.YP, (float)java.lang.Math.PI);
            p.scale(-0.025F, -0.025F, -0.025F);
            p.translate(s, -y, 0);
            put(p.last().pose());
        }
        out.close();
        System.out.println("행렬 " + n + "벌");
    }
}
