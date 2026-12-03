using System.Net;
using System.Net.Sockets;

namespace GameEngine.Scripting.Networking;

/// <summary>A nonblocking datagram transport. Pump from the same game thread that owns the session.</summary>
public sealed class GameplaySocket : IDisposable
{
    private readonly Socket m_Socket;
    private readonly byte[] m_Buffer = new byte[GameplayProtocol.DatagramLimit + 1];

    public GameplaySocket(IPEndPoint bind)
    {
        m_Socket = new Socket(bind.AddressFamily, SocketType.Dgram, ProtocolType.Udp);
        try
        {
            m_Socket.Bind(bind);
            m_Socket.Blocking = false;
        }
        catch
        {
            m_Socket.Dispose();
            throw;
        }
    }

    public IPEndPoint LocalEndpoint => (IPEndPoint)m_Socket.LocalEndPoint!;

    public void Send(IPEndPoint destination, byte[] packet)
    {
        try { m_Socket.SendTo(packet, destination); }
        catch (SocketException e) when (e.SocketErrorCode is SocketError.WouldBlock or SocketError.NoBufferSpaceAvailable) { }
    }

    public void Pump(Action<IPEndPoint, byte[]> receive)
    {
        EndPoint source = LocalEndpoint;
        for (int i = 0; i < 128; ++i)
        {
            int length;
            try { length = m_Socket.ReceiveFrom(m_Buffer, ref source); }
            catch (SocketException e) when (e.SocketErrorCode == SocketError.WouldBlock) { break; }
            catch (SocketException e) when (e.SocketErrorCode is SocketError.MessageSize or SocketError.ConnectionReset) { continue; }
            if (length <= GameplayProtocol.DatagramLimit)
                receive((IPEndPoint)source, m_Buffer[..length]);
        }
    }

    public void Dispose() => m_Socket.Dispose();
}
